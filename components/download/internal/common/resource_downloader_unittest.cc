// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/internal/common/resource_downloader.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/task_environment.h"
#include "base/test/test_simple_task_runner.h"
#include "components/download/public/common/download_url_parameters.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace download {
namespace {

class NoOpFactory : public network::SharedURLLoaderFactory {
 public:
  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader>,
      int32_t,
      uint32_t,
      const network::ResourceRequest&,
      mojo::PendingRemote<network::mojom::URLLoaderClient>,
      const net::MutableNetworkTrafficAnnotationTag&) override {}
  void Clone(mojo::PendingReceiver<network::mojom::URLLoaderFactory>) override {
  }
  std::unique_ptr<network::PendingSharedURLLoaderFactory> Clone() override {
    return nullptr;
  }

 private:
  ~NoOpFactory() override = default;
};

TEST(ResourceDownloaderTest, DestroysCallbacksOnDelegateTaskRunner) {
  base::test::TaskEnvironment task_environment;
  auto delegate_runner = base::MakeRefCounted<base::TestSimpleTaskRunner>();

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
      base::MakeRefCounted<NoOpFactory>(), {}, "", GURL(), GURL(),
      /*is_new_download=*/true, /*is_parallel_request=*/false,
      mojo::NullRemote(), /*is_background_mode=*/false, delegate_runner)
      .reset();

  EXPECT_FALSE(destroyed);
  delegate_runner->RunPendingTasks();
  EXPECT_TRUE(destroyed);
}

}  // namespace
}  // namespace download
