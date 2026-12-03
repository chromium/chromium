// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/proxy_bypass_url_loader_factory.h"

#include <cstdint>
#include <memory>

#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/load_flags.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_net {

namespace {

class ProxyBypassURLLoaderFactoryTest : public testing::Test {
 protected:
  base::test::TaskEnvironment task_environment_;
};

TEST_F(ProxyBypassURLLoaderFactoryTest, InjectsLoadFlags) {
  network::TestURLLoaderFactory test_url_loader_factory;
  auto weak_wrapper =
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory);
  auto bypass_factory =
      base::MakeRefCounted<ProxyBypassURLLoaderFactory>(weak_wrapper);

  auto send_and_get_load_flags = [&](network::mojom::URLLoaderFactory* factory,
                                     const GURL& url, int initial_flags) {
    base::test::TestFuture<int> load_flags_future;
    test_url_loader_factory.SetInterceptor(base::BindLambdaForTesting(
        [&](const network::ResourceRequest& intercepted_request) {
          if (intercepted_request.url == url) {
            load_flags_future.SetValue(intercepted_request.load_flags);
          }
        }));

    auto request = std::make_unique<network::ResourceRequest>();
    request->url = url;
    request->load_flags = initial_flags;
    auto loader = network::SimpleURLLoader::Create(
        std::move(request), TRAFFIC_ANNOTATION_FOR_TESTS);
    // Exercises `Clone(PendingReceiver)` as `OAuth2AccessTokenFetcherImpl`
    // does when `RETRY_ON_NETWORK_CHANGE` is configured.
    loader->SetRetryOptions(1,
                            network::SimpleURLLoader::RETRY_ON_NETWORK_CHANGE);
    loader->DownloadToStringOfUnboundedSizeUntilCrashAndDie(factory,
                                                            base::DoNothing());
    const int load_flags = load_flags_future.Get();
    test_url_loader_factory.SetInterceptor(base::NullCallback());
    return load_flags;
  };

  constexpr int kExpectedBypassFlags =
      net::LOAD_BYPASS_PROXY | net::LOAD_DISABLE_CERT_NETWORK_FETCHES;

  // Direct request preserves existing flags and adds proxy-bypass flags.
  const int direct_flags = send_and_get_load_flags(
      bypass_factory.get(), GURL("https://oauth2.googleapis.com/token"),
      net::LOAD_DISABLE_CACHE);
  EXPECT_EQ(net::LOAD_DISABLE_CACHE | kExpectedBypassFlags,
            direct_flags & (net::LOAD_DISABLE_CACHE | kExpectedBypassFlags));

  // `PendingSharedURLLoaderFactory` clone also injects proxy-bypass flags.
  scoped_refptr<network::SharedURLLoaderFactory> cloned_factory =
      network::SharedURLLoaderFactory::Create(bypass_factory->Clone());
  const int cloned_flags = send_and_get_load_flags(
      cloned_factory.get(),
      GURL("https://oauth2.googleapis.com/oauth2/v2/IssueToken"),
      net::LOAD_NORMAL);
  EXPECT_EQ(kExpectedBypassFlags, cloned_flags & kExpectedBypassFlags);
  cloned_factory.reset();

  // Mojo-cloned pipe stays alive and injects proxy-bypass flags even after the
  // original `scoped_refptr` is released.
  mojo::Remote<network::mojom::URLLoaderFactory> mojo_clone;
  bypass_factory->Clone(mojo_clone.BindNewPipeAndPassReceiver());
  bypass_factory.reset();
  EXPECT_FALSE(weak_wrapper->HasOneRef());
  const int mojo_cloned_flags = send_and_get_load_flags(
      mojo_clone.get(), GURL("https://oauth2.googleapis.com/oauth2/v4/token"),
      net::LOAD_NORMAL);
  EXPECT_EQ(kExpectedBypassFlags, mojo_cloned_flags & kExpectedBypassFlags);

  // Closing the cloned pipe disconnects the `ReceiverSet` entry and destroys
  // `ProxyBypassURLLoaderFactory`, releasing its reference to `weak_wrapper`.
  mojo_clone.reset();
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return weak_wrapper->HasOneRef(); }));
  weak_wrapper->Detach();
}

TEST_F(ProxyBypassURLLoaderFactoryTest,
       CloneReturnsNullWhenWrappedCloneIsNull) {
  class NonCloneableSharedURLLoaderFactory
      : public network::SharedURLLoaderFactory {
   public:
    void CreateLoaderAndStart(
        mojo::PendingReceiver<network::mojom::URLLoader> loader,
        int32_t request_id,
        uint32_t options,
        const network::ResourceRequest& request,
        mojo::PendingRemote<network::mojom::URLLoaderClient> client,
        const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
        override {}
    void Clone(mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver)
        override {}
    std::unique_ptr<network::PendingSharedURLLoaderFactory> Clone() override {
      return nullptr;
    }

   private:
    ~NonCloneableSharedURLLoaderFactory() override = default;
  };

  auto bypass_factory = base::MakeRefCounted<ProxyBypassURLLoaderFactory>(
      base::MakeRefCounted<NonCloneableSharedURLLoaderFactory>());
  EXPECT_EQ(nullptr, bypass_factory->Clone());
}

}  // namespace
}  // namespace enterprise_net
