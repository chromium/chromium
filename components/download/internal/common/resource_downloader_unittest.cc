// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/internal/common/resource_downloader.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_simple_task_runner.h"
#include "components/download/public/common/download_url_parameters.h"
#include "net/http/http_request_headers.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace download {
namespace {

TEST(ResourceDownloaderTest, DestroysCallbacksOnDelegateTaskRunner) {
  base::test::TaskEnvironment task_environment;
  auto delegate_runner = base::MakeRefCounted<base::TestSimpleTaskRunner>();
  network::TestURLLoaderFactory factory;

  bool destroyed = false;
  auto tracker = std::make_unique<base::ScopedClosureRunner>(
      base::BindOnce([](bool* flag) { *flag = true; }, &destroyed));

  auto params = std::make_unique<DownloadUrlParameters>(
      GURL("https://example.com/a"), TRAFFIC_ANNOTATION_FOR_TESTS);
  params->set_callback(
      base::BindOnce([](std::unique_ptr<base::ScopedClosureRunner>,
                        DownloadItem*, DownloadInterruptReason) {},
                     std::move(tracker)));

  auto request = std::make_unique<network::ResourceRequest>();
  request->url = params->url();
  ResourceDownloader::BeginDownload(
      /*delegate=*/nullptr, std::move(params), std::move(request),
      factory.GetSafeWeakWrapper(), {}, "", GURL(), GURL(),
      /*is_new_download=*/true, /*is_parallel_request=*/false,
      mojo::NullRemote(), /*is_background_mode=*/false, delegate_runner)
      .reset();

  EXPECT_FALSE(destroyed);
  delegate_runner->RunPendingTasks();
  EXPECT_TRUE(destroyed);
}

TEST(ResourceDownloaderTest, StripAuthorizationOnCrossOriginRedirect) {
  base::test::TaskEnvironment task_environment;
  network::TestURLLoaderFactory factory(/*observe_loader_requests=*/true);

  auto params = std::make_unique<DownloadUrlParameters>(
      GURL("https://a.example.com/start"), TRAFFIC_ANNOTATION_FOR_TESTS);
  params->set_cross_origin_redirects(network::mojom::RedirectMode::kFollow);
  auto request = std::make_unique<network::ResourceRequest>();
  request->url = params->url();
  request->headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                             "Bearer secret");

  auto downloader = ResourceDownloader::BeginDownload(
      /*delegate=*/nullptr, std::move(params), std::move(request),
      factory.GetSafeWeakWrapper(), {}, "", GURL(), GURL(),
      /*is_new_download=*/true, /*is_parallel_request=*/false,
      mojo::NullRemote(), /*is_background_mode=*/false,
      base::MakeRefCounted<base::TestSimpleTaskRunner>());

  network::TestURLLoaderFactory::PendingRequest* pending_request =
      factory.GetPendingRequest(0);
  ASSERT_TRUE(pending_request);
  ASSERT_TRUE(pending_request->test_url_loader);

  net::RedirectInfo same_origin_redirect;
  same_origin_redirect.new_url = GURL("https://a.example.com/same");
  pending_request->client->OnReceiveRedirect(
      same_origin_redirect, network::mojom::URLResponseHead::New());

  net::RedirectInfo cross_origin_redirect;
  cross_origin_redirect.new_url = GURL("https://b.example.com/cross");
  pending_request->client->OnReceiveRedirect(
      cross_origin_redirect, network::mojom::URLResponseHead::New());

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return pending_request->test_url_loader->follow_redirect_params().size() ==
           2;
  }));
  EXPECT_THAT(pending_request->test_url_loader->follow_redirect_params()[0]
                  .headers_update_params.removed_headers,
              testing::IsEmpty());
  EXPECT_THAT(pending_request->test_url_loader->follow_redirect_params()[1]
                  .headers_update_params.removed_headers,
              testing::ElementsAre(net::HttpRequestHeaders::kAuthorization));
}

}  // namespace
}  // namespace download
