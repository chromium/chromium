// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/public/common/download_utils.h"

#include <optional>

#include "base/files/file_path.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/download/public/common/download_create_info.h"
#include "components/download/public/common/download_features.h"
#include "components/download/public/common/download_item_impl.h"
#include "components/download/public/common/mock_download_item.h"
#include "crypto/hash.h"
#include "net/base/net_errors.h"
#include "net/cert/cert_status_flags.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include <string_view>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/android/content_uri_test_utils.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/download/internal/common/download_utils_internal.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace download {
namespace {

TEST(DownloadUtilsTest, AutoResumeAttemptLimit) {
  testing::NiceMock<MockDownloadItem> item;
  const GURL url("https://example.com/download");
  const base::FilePath target_path(FILE_PATH_LITERAL("download"));
  ON_CALL(item, GetState())
      .WillByDefault(testing::Return(DownloadItem::INTERRUPTED));
  ON_CALL(item, GetURL()).WillByDefault(testing::ReturnRef(url));
  ON_CALL(item, GetTargetFilePath())
      .WillByDefault(testing::ReturnRef(target_path));
  ON_CALL(item, GetLastReason())
      .WillByDefault(
          testing::Return(DOWNLOAD_INTERRUPT_REASON_NETWORK_TIMEOUT));

  EXPECT_CALL(item, GetAutoResumeCount())
      .WillOnce(testing::Return(DownloadItemImpl::kMaxAutoResumeAttempts - 1));
  EXPECT_TRUE(IsInterruptedDownloadAutoResumable(&item, 1024));

  EXPECT_CALL(item, GetAutoResumeCount())
      .WillOnce(testing::Return(DownloadItemImpl::kMaxAutoResumeAttempts));
  EXPECT_FALSE(IsInterruptedDownloadAutoResumable(&item, 1024));
}

TEST(DownloadUtilsTest, HandleServerResponse200) {
  scoped_refptr<net::HttpResponseHeaders> headers(
      new net::HttpResponseHeaders("HTTP/1.1 200 OK"));
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            HandleSuccessfulServerResponse(*headers.get(), nullptr,
                                           /*fetch_error_body=*/false));
}

TEST(DownloadUtilsTest, HandleServerResponse200_RangeRequest) {
  // Arbitrary range request must expect HTTP 206 as a successful response.
  scoped_refptr<net::HttpResponseHeaders> headers(
      new net::HttpResponseHeaders("HTTP/1.1 200 OK"));
  DownloadSaveInfo save_info;
  save_info.range_request_to = 100;
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_SERVER_BAD_CONTENT,
            HandleSuccessfulServerResponse(*headers.get(), &save_info,
                                           /*fetch_error_body=*/false));
}

TEST(DownloadUtilsTest, HandleServerResponse206_RangeRequest) {
  scoped_refptr<net::HttpResponseHeaders> headers(
      new net::HttpResponseHeaders("HTTP/1.1 206 Partial Content"));
  headers->AddHeader("Content-Range", "bytes 105-125/500");
  DownloadSaveInfo save_info;
  save_info.range_request_from = 100;
  EXPECT_TRUE(save_info.IsArbitraryRangeRequest());
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            HandleSuccessfulServerResponse(*headers.get(), &save_info,
                                           /*fetch_error_body=*/false));
}

void VerifyRangeHeader(DownloadUrlParameters* params,
                       const std::string& expected_range_header) {
  auto resource_request = CreateResourceRequest(params);
  EXPECT_EQ(expected_range_header, resource_request->headers.GetHeader(
                                       net::HttpRequestHeaders::kRange));
  ASSERT_FALSE(
      resource_request->headers.HasHeader(net::HttpRequestHeaders::kIfRange));
}

TEST(DownloadUtilsTest, CreateResourceRequest) {
  auto params = std::make_unique<DownloadUrlParameters>(
      GURL(), TRAFFIC_ANNOTATION_FOR_TESTS);
  params->set_use_if_range(false);
  params->set_range_request_offset(100, kInvalidRange);
  VerifyRangeHeader(params.get(), "bytes=100-");
  params->set_offset(5);
  VerifyRangeHeader(params.get(), "bytes=105-");

  params->set_offset(0);
  params->set_range_request_offset(100, 200);
  VerifyRangeHeader(params.get(), "bytes=100-200");
  params->set_offset(5);
  VerifyRangeHeader(params.get(), "bytes=105-200");

  params->set_offset(0);
  params->set_range_request_offset(kInvalidRange, 200);
  VerifyRangeHeader(params.get(), "bytes=-200");
  params->set_offset(5);
  VerifyRangeHeader(params.get(), "bytes=-195");
}

TEST(DownloadUtilsTest, IsContentDispositionAttachmentInHead) {
  network::mojom::URLResponseHead response_head;
  EXPECT_FALSE(IsContentDispositionAttachmentInHead(response_head));

  net::HttpResponseHeaders::Builder builder(net::HttpVersion(1, 1), "200 OK");
  response_head.headers = builder.Build();
  EXPECT_FALSE(IsContentDispositionAttachmentInHead(response_head));

  builder.AddHeader("Content-Disposition", "attachment");
  response_head.headers = builder.Build();
  EXPECT_TRUE(IsContentDispositionAttachmentInHead(response_head));
}

TEST(DownloadUtilsTest, CreateResourceRequestWithPermissionsPolicy) {
  // TODO(crbug.com/382291442): Remove feature enablement once feature launched.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      network::features::kPopulatePermissionsPolicyOnRequest);

  auto params = std::make_unique<DownloadUrlParameters>(
      GURL(), TRAFFIC_ANNOTATION_FOR_TESTS);
  url::Origin origin = url::Origin::Create(GURL("https://a.test"));
  const std::unique_ptr<network::PermissionsPolicy> permissions_policy =
      network::PermissionsPolicy::CreateFromParsedPolicy(
          {{{network::mojom::PermissionsPolicyFeature::kStorageAccessAPI,
             /*allowed_origins=*/
             {*network::OriginWithPossibleWildcards::FromOrigin(origin)},
             /*self_if_matches=*/std::nullopt,
             /*matches_all_origins=*/false,
             /*matches_opaque_src=*/false}}},
          origin);
  params->set_permissions_policy(permissions_policy.get());
  auto resource_request = CreateResourceRequest(params.get());
  EXPECT_EQ(*resource_request->permissions_policy, *permissions_policy);
}

// TODO(crbug.com/382291442): Remove test once feature launched.
TEST(DownloadUtilsTest,
     CreateResourceRequestWithPermissionsPolicy_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      network::features::kPopulatePermissionsPolicyOnRequest);

  auto params = std::make_unique<DownloadUrlParameters>(
      GURL(), TRAFFIC_ANNOTATION_FOR_TESTS);
  url::Origin origin = url::Origin::Create(GURL("https://a.test"));
  const std::unique_ptr<network::PermissionsPolicy> permissions_policy =
      network::PermissionsPolicy::CreateFromParsedPolicy(
          {{{network::mojom::PermissionsPolicyFeature::kStorageAccessAPI,
             /*allowed_origins=*/
             {*network::OriginWithPossibleWildcards::FromOrigin(origin)},
             /*self_if_matches=*/std::nullopt,
             /*matches_all_origins=*/false,
             /*matches_opaque_src=*/false}}},
          origin);
  params->set_permissions_policy(permissions_policy.get());
  auto resource_request = CreateResourceRequest(params.get());
  EXPECT_EQ(resource_request->permissions_policy, std::nullopt);
}

// Regression test for crbug.com/500510384.
// Scenario: Resumption was attempted, but offset was clamped to 0.
TEST(DownloadUtilsTest, HandleServerResponse200_ClampedOffsetClearsHash) {
  scoped_refptr<net::HttpResponseHeaders> headers(
      new net::HttpResponseHeaders("HTTP/1.1 200 OK"));
  DownloadSaveInfo save_info;
  save_info.offset = 0;
  save_info.hash_state = crypto::hash::Hasher(crypto::hash::kSha256);

  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            HandleSuccessfulServerResponse(*headers, &save_info,
                                           /*fetch_error_body=*/false));

  // Verification that the hash state was cleared.
  EXPECT_FALSE(save_info.hash_state.has_value());
}

// A net::ERR_ABORTED completion on a non-Service-Worker download is a user
// cancellation (the historical laptop-lid-close heuristic), which is terminal
// and non-resumable.
TEST(DownloadUtilsTest, AbortedNonServiceWorkerIsUserCanceled) {
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_USER_CANCELED,
            HandleRequestCompletionStatus(
                net::ERR_ABORTED, /*has_strong_validators=*/false,
                /*cert_status=*/0, /*is_partial_request=*/false,
                DOWNLOAD_INTERRUPT_REASON_NONE,
                /*is_served_from_service_worker=*/false));
}

// A net::ERR_ABORTED completion on a Service-Worker-served download is a
// transient body-transmission failure, so it must map to a resumable
// NETWORK_FAILED rather than a terminal USER_CANCELED. (crbug.com/40410035)
TEST(DownloadUtilsTest, AbortedServiceWorkerIsNetworkFailed) {
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NETWORK_FAILED,
            HandleRequestCompletionStatus(
                net::ERR_ABORTED, /*has_strong_validators=*/false,
                /*cert_status=*/0, /*is_partial_request=*/false,
                DOWNLOAD_INTERRUPT_REASON_NONE,
                /*is_served_from_service_worker=*/true));
}

// A certificate error on an aborted request still takes precedence over the
// Service Worker remapping.
TEST(DownloadUtilsTest, AbortedServiceWorkerWithCertErrorIsCertProblem) {
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_SERVER_CERT_PROBLEM,
            HandleRequestCompletionStatus(
                net::ERR_ABORTED, /*has_strong_validators=*/false,
                net::CERT_STATUS_DATE_INVALID, /*is_partial_request=*/false,
                DOWNLOAD_INTERRUPT_REASON_NONE,
                /*is_served_from_service_worker=*/true));
}

TEST(DownloadUtilsTest, HandleResponseHeadersPopulatesSaveInfoLastModified) {
  // Case 1: Headers have Last-Modified but no strong validators.
  // create_info.last_modified remains empty, but save_info->last_modified is populated.
  {
    net::HttpResponseHeaders::Builder builder(net::HttpVersion(1, 1), "200 OK");
    builder.AddHeader("Last-Modified", "Wed, 21 Oct 2015 07:28:00 GMT");
    scoped_refptr<net::HttpResponseHeaders> headers = builder.Build();
    ASSERT_FALSE(headers->HasStrongValidators());

    DownloadCreateInfo create_info;
    create_info.save_info = std::make_unique<DownloadSaveInfo>();

    HandleResponseHeaders(headers.get(), &create_info);
    EXPECT_TRUE(create_info.last_modified.empty());
    EXPECT_EQ("Wed, 21 Oct 2015 07:28:00 GMT",
              create_info.save_info->last_modified);
  }

  // Case 2: Headers have strong validator (ETag).
  // Both create_info.last_modified and save_info->last_modified are populated.
  {
    net::HttpResponseHeaders::Builder builder(net::HttpVersion(1, 1), "200 OK");
    builder.AddHeader("ETag", "\"xyz\"");
    builder.AddHeader("Last-Modified", "Wed, 21 Oct 2015 07:28:00 GMT");
    scoped_refptr<net::HttpResponseHeaders> headers = builder.Build();
    ASSERT_TRUE(headers->HasStrongValidators());

    DownloadCreateInfo create_info;
    create_info.save_info = std::make_unique<DownloadSaveInfo>();

    HandleResponseHeaders(headers.get(), &create_info);
    EXPECT_EQ("Wed, 21 Oct 2015 07:28:00 GMT", create_info.last_modified);
    EXPECT_EQ("Wed, 21 Oct 2015 07:28:00 GMT",
              create_info.save_info->last_modified);
  }
}

TEST(DownloadUtilsTest, IsCompatiblePartialResumeContinuation_Compatible) {
  auto initial_headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader("Access-Control-Allow-Origin", "https://example.com")
          .AddHeader("Access-Control-Allow-Credentials", "true")
          .AddHeader("ETag", "\"v1\"")
          .AddHeader("Last-Modified", "Wed, 21 Oct 2015 07:28:00 GMT")
          .Build();

  // Matching CORS headers and matching validators.
  {
    auto candidate =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader("Content-Range", "bytes 10-19/20")
            .AddHeader("Access-Control-Allow-Origin", "https://example.com")
            .AddHeader("Access-Control-Allow-Credentials", "TRUE")
            .AddHeader("ETag", "\"v1\"")
            .AddHeader("Last-Modified", "Wed, 21 Oct 2015 07:28:00 GMT")
            .Build();
    EXPECT_TRUE(
        IsCompatiblePartialResumeContinuation(*initial_headers, *candidate));
  }

  // Omitted ETag and Last-Modified on the 206 continuation.
  {
    auto candidate =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader("Content-Range", "bytes 10-19/20")
            .AddHeader("Access-Control-Allow-Origin", "https://example.com")
            .AddHeader("Access-Control-Allow-Credentials", "true")
            .Build();
    EXPECT_TRUE(
        IsCompatiblePartialResumeContinuation(*initial_headers, *candidate));
  }

  // No ACAO on initial 200.
  {
    auto headerless_initial =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
            .Build();
    auto candidate = net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                                       "206 Partial Content")
                         .AddHeader("Content-Range", "bytes 10-19/20")
                         .Build();
    EXPECT_TRUE(
        IsCompatiblePartialResumeContinuation(*headerless_initial, *candidate));
  }
}

TEST(DownloadUtilsTest, IsCompatiblePartialResumeContinuation_Rejected) {
  auto initial_200 =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader("Access-Control-Allow-Origin", "https://example.com")
          .AddHeader("Access-Control-Allow-Credentials", "true")
          .AddHeader("ETag", "\"v1\"")
          .AddHeader("Last-Modified", "Wed, 21 Oct 2015 07:28:00 GMT")
          .Build();

  // Non-2xx initial response.
  {
    auto initial_404 = net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                                         "404 Not Found")
                           .Build();
    auto candidate = net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                                       "206 Partial Content")
                         .AddHeader("Content-Range", "bytes 10-19/20")
                         .Build();
    EXPECT_FALSE(
        IsCompatiblePartialResumeContinuation(*initial_404, *candidate));
  }

  // Non-206 candidate response.
  {
    auto candidate_200 =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
            .AddHeader("Access-Control-Allow-Origin", "https://example.com")
            .AddHeader("Access-Control-Allow-Credentials", "true")
            .Build();
    EXPECT_FALSE(
        IsCompatiblePartialResumeContinuation(*initial_200, *candidate_200));
  }

  // Byte-0 206 restart.
  {
    auto candidate_byte_zero =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader("Content-Range", "bytes 0-19/20")
            .AddHeader("Access-Control-Allow-Origin", "https://example.com")
            .AddHeader("Access-Control-Allow-Credentials", "true")
            .Build();
    EXPECT_FALSE(IsCompatiblePartialResumeContinuation(*initial_200,
                                                       *candidate_byte_zero));
  }

  // 206 missing Content-Range.
  {
    auto candidate_no_range =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader("Access-Control-Allow-Origin", "https://example.com")
            .AddHeader("Access-Control-Allow-Credentials", "true")
            .Build();
    EXPECT_FALSE(IsCompatiblePartialResumeContinuation(*initial_200,
                                                       *candidate_no_range));
  }

  // Dropped ACAO.
  {
    auto candidate_dropped_acao =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader("Content-Range", "bytes 10-19/20")
            .AddHeader("Access-Control-Allow-Credentials", "true")
            .Build();
    EXPECT_FALSE(IsCompatiblePartialResumeContinuation(
        *initial_200, *candidate_dropped_acao));
  }

  // Mismatched ACAO.
  {
    auto candidate_mismatched_acao =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader("Content-Range", "bytes 10-19/20")
            .AddHeader("Access-Control-Allow-Origin", "https://other.example")
            .AddHeader("Access-Control-Allow-Credentials", "true")
            .Build();
    EXPECT_FALSE(IsCompatiblePartialResumeContinuation(
        *initial_200, *candidate_mismatched_acao));
  }

  // Dropped ACAC.
  {
    auto candidate_dropped_acac =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader("Content-Range", "bytes 10-19/20")
            .AddHeader("Access-Control-Allow-Origin", "https://example.com")
            .Build();
    EXPECT_FALSE(IsCompatiblePartialResumeContinuation(
        *initial_200, *candidate_dropped_acac));
  }

  // Mismatched ACAC.
  {
    auto candidate_mismatched_acac =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader("Content-Range", "bytes 10-19/20")
            .AddHeader("Access-Control-Allow-Origin", "https://example.com")
            .AddHeader("Access-Control-Allow-Credentials", "false")
            .Build();
    EXPECT_FALSE(IsCompatiblePartialResumeContinuation(
        *initial_200, *candidate_mismatched_acac));
  }

  // Conflicting ETag.
  {
    auto candidate_bad_etag =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader("Content-Range", "bytes 10-19/20")
            .AddHeader("Access-Control-Allow-Origin", "https://example.com")
            .AddHeader("Access-Control-Allow-Credentials", "true")
            .AddHeader("ETag", "\"v2\"")
            .Build();
    EXPECT_FALSE(IsCompatiblePartialResumeContinuation(*initial_200,
                                                       *candidate_bad_etag));
  }

  // Conflicting Last-Modified.
  {
    auto candidate_bad_last_modified =
        net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1),
                                          "206 Partial Content")
            .AddHeader("Content-Range", "bytes 10-19/20")
            .AddHeader("Access-Control-Allow-Origin", "https://example.com")
            .AddHeader("Access-Control-Allow-Credentials", "true")
            .AddHeader("Last-Modified", "Thu, 22 Oct 2015 07:28:00 GMT")
            .Build();
    EXPECT_FALSE(IsCompatiblePartialResumeContinuation(
        *initial_200, *candidate_bad_last_modified));
  }
}

#if BUILDFLAG(IS_ANDROID)
TEST(DownloadUtilsTest, SelectIntermediateUriDisplayName) {
  const base::FilePath content_uri("content://org.chromium.test.provider/123");
  const base::FilePath file_path("/storage/emulated/0/Download/evil.apk");
  const base::FilePath queried_name("provider_evil.apk");
  const base::FilePath suggested_name("suggested_safe.txt");

  EXPECT_EQ(queried_name, SelectIntermediateUriDisplayName(
                              content_uri, queried_name, suggested_name));
  EXPECT_TRUE(SelectIntermediateUriDisplayName(content_uri, base::FilePath(),
                                               suggested_name)
                  .empty());
  EXPECT_EQ(queried_name, SelectIntermediateUriDisplayName(
                              file_path, queried_name, suggested_name));
  EXPECT_EQ(suggested_name, SelectIntermediateUriDisplayName(
                                file_path, base::FilePath(), suggested_name));
}

using ContentUriFactory =
    std::optional<base::FilePath> (*)(const base::FilePath&);

void VerifyDetermineLocalPathForContentUri(
    std::string_view file_name_on_disk,
    const GURL& url,
    ContentUriFactory make_uri,
    const base::FilePath& expected_display_name) {
  base::ScopedTempDir temp_dir;
  base::test::TaskEnvironment task_environment;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath file = temp_dir.GetPath().Append(file_name_on_disk);
  ASSERT_TRUE(base::WriteFile(file, "payload"));

  std::optional<base::FilePath> content_uri = make_uri(file);
  ASSERT_TRUE(content_uri.has_value());

  testing::NiceMock<MockDownloadItem> item;
  ON_CALL(item, GetOriginalUrl()).WillByDefault(testing::ReturnRef(url));
  ON_CALL(item, GetReferrerUrl()).WillByDefault(testing::ReturnRef(url));
  ON_CALL(item, GetMimeType())
      .WillByDefault(testing::Return("application/octet-stream"));
  ON_CALL(item, GetFileNameToReportUser())
      .WillByDefault(testing::Return(base::FilePath("stale_safe.txt")));

  base::test::TestFuture<const base::FilePath&, const base::FilePath&> future;
  DetermineLocalPath(&item, *content_uri, future.GetCallback());
  const auto& [local_path, file_name] = future.Get();

  EXPECT_EQ(*content_uri, local_path);
  EXPECT_EQ(expected_display_name, file_name);
}

TEST(DownloadUtilsTest,
     DetermineLocalPathDoesNotEchoReportedNameWhenDisplayNameUnavailable) {
  VerifyDetermineLocalPathForContentUri(
      "evil.apk", GURL("https://example.com/evil.apk"),
      &base::test::android::GetInMemoryContentUriFromCacheDirFilePath,
      base::FilePath());
}

TEST(DownloadUtilsTest,
     DetermineLocalPathReturnsProviderDisplayNameInsteadOfReportedName) {
  VerifyDetermineLocalPathForContentUri(
      "evil.apk", GURL("https://example.com/safe.txt"),
      &base::test::android::GetInMemoryContentDocumentUriFromCacheDirFilePath,
      base::FilePath("evil.apk"));
}

TEST(DownloadUtilsTest,
     DetermineLocalPathReturnsFileProviderDisplayNameViaCollectionBridge) {
  VerifyDetermineLocalPathForContentUri(
      "evil.apk", GURL("https://example.com/safe.txt"),
      &base::test::android::GetContentUriFromCacheDirFilePath,
      base::FilePath("evil.apk"));
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace download
