// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromecast/browser/cast_web_service.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/test/test_future.h"
#include "content/public/browser/dom_storage_context.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/storage_usage_info.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_client_initializer.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/test/test_cookie_manager.h"
#include "services/network/test/test_network_context.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace chromecast {
namespace {

class FakeCookieManager : public network::TestCookieManager {
 public:
  FakeCookieManager(
      mojo::PendingReceiver<network::mojom::CookieManager> receiver,
      base::RepeatingClosure on_flush_requested)
      : on_flush_requested_(std::move(on_flush_requested)),
        receiver_(this, std::move(receiver)) {}

  ~FakeCookieManager() override {
    receiver_.reset();
    pending_flush_callback_.Reset();
  }

  void FlushCookieStore(FlushCookieStoreCallback callback) override {
    ++flush_calls_;
    pending_flush_callback_ = std::move(callback);
    if (on_flush_requested_) {
      on_flush_requested_.Run();
    }
  }

  int flush_calls() const { return flush_calls_; }
  void CompleteFlush() { std::move(pending_flush_callback_).Run(); }
  void Disconnect() {
    receiver_.reset();
    pending_flush_callback_.Reset();
  }

 private:
  int flush_calls_ = 0;
  base::RepeatingClosure on_flush_requested_;
  FlushCookieStoreCallback pending_flush_callback_;
  mojo::Receiver<network::mojom::CookieManager> receiver_;
};

class FakeNetworkContext : public network::TestNetworkContext {
 public:
  FakeNetworkContext(
      mojo::PendingReceiver<network::mojom::NetworkContext> receiver,
      base::RepeatingClosure on_flush_requested)
      : on_flush_requested_(std::move(on_flush_requested)),
        receiver_(this, std::move(receiver)) {}

  void GetCookieManager(mojo::PendingReceiver<network::mojom::CookieManager>
                            cookie_manager) override {
    cookie_manager_ = std::make_unique<FakeCookieManager>(
        std::move(cookie_manager), on_flush_requested_);
  }

  FakeCookieManager* cookie_manager() const { return cookie_manager_.get(); }
  void DisconnectCookieManager() {
    if (cookie_manager_) {
      cookie_manager_->Disconnect();
    }
  }

 private:
  base::RepeatingClosure on_flush_requested_;
  std::unique_ptr<FakeCookieManager> cookie_manager_;
  mojo::Receiver<network::mojom::NetworkContext> receiver_;
};

class CastWebServiceTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::TestContentClientInitializer content_client_initializer_;
  content::TestBrowserContext browser_context_;
};

TEST_F(CastWebServiceTest,
       FlushPersistentStorageCompletesImmediatelyWithNoLoadedPartitions) {
  CastWebService web_service(&browser_context_, /*window_manager=*/nullptr);

  base::test::TestFuture<void> flush_done;
  web_service.FlushPersistentStorage(flush_done.GetCallback());
  EXPECT_TRUE(flush_done.IsReady());
}

TEST_F(CastWebServiceTest,
       FlushPersistentStorageWaitsForCookieStoreFlushBeforeCompleting) {
  content::StoragePartition* partition =
      browser_context_.GetDefaultStoragePartition();
  ASSERT_NE(partition, nullptr);

  base::test::TestFuture<void> cookie_flush_requested;
  mojo::PendingRemote<network::mojom::NetworkContext> network_context_remote;
  FakeNetworkContext fake_network_context(
      network_context_remote.InitWithNewPipeAndPassReceiver(),
      cookie_flush_requested.GetRepeatingCallback());
  partition->SetNetworkContextForTesting(std::move(network_context_remote));

  ASSERT_NE(partition->GetCookieManagerForBrowserProcess(), nullptr);
  ASSERT_NE(partition->GetDOMStorageContext(), nullptr);

  CastWebService web_service(&browser_context_, /*window_manager=*/nullptr);

  base::test::TestFuture<void> flush_done;
  web_service.FlushPersistentStorage(flush_done.GetCallback());

  ASSERT_TRUE(cookie_flush_requested.Wait());
  ASSERT_NE(fake_network_context.cookie_manager(), nullptr);
  EXPECT_EQ(1, fake_network_context.cookie_manager()->flush_calls());
  base::test::TestFuture<const std::vector<content::StorageUsageInfo>&>
      dom_fence;
  partition->GetDOMStorageContext()->GetLocalStorageUsage(
      dom_fence.GetCallback());
  ASSERT_TRUE(dom_fence.Wait());
  EXPECT_FALSE(flush_done.IsReady());

  fake_network_context.cookie_manager()->CompleteFlush();
  EXPECT_TRUE(flush_done.Wait());
}

TEST_F(CastWebServiceTest,
       FlushPersistentStorageCompletesWhenCookieManagerDisconnects) {
  content::StoragePartition* partition =
      browser_context_.GetDefaultStoragePartition();
  ASSERT_NE(partition, nullptr);

  base::test::TestFuture<void> cookie_flush_requested;
  mojo::PendingRemote<network::mojom::NetworkContext> network_context_remote;
  FakeNetworkContext fake_network_context(
      network_context_remote.InitWithNewPipeAndPassReceiver(),
      cookie_flush_requested.GetRepeatingCallback());
  partition->SetNetworkContextForTesting(std::move(network_context_remote));

  ASSERT_NE(partition->GetCookieManagerForBrowserProcess(), nullptr);
  ASSERT_NE(partition->GetDOMStorageContext(), nullptr);

  CastWebService web_service(&browser_context_, /*window_manager=*/nullptr);

  base::test::TestFuture<void> flush_done;
  web_service.FlushPersistentStorage(flush_done.GetCallback());

  ASSERT_TRUE(cookie_flush_requested.Wait());
  base::test::TestFuture<const std::vector<content::StorageUsageInfo>&>
      dom_fence;
  partition->GetDOMStorageContext()->GetLocalStorageUsage(
      dom_fence.GetCallback());
  ASSERT_TRUE(dom_fence.Wait());
  EXPECT_FALSE(flush_done.IsReady());

  fake_network_context.DisconnectCookieManager();
  EXPECT_TRUE(flush_done.Wait());
}

}  // namespace
}  // namespace chromecast
