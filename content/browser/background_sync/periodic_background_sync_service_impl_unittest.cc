// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/background_sync/periodic_background_sync_service_impl.h"

#include <memory>
#include <optional>
#include <vector>

#include "base/test/test_future.h"
#include "content/browser/background_sync/background_sync_service_impl_test_harness.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/schemeful_site.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {

class PeriodicBackgroundSyncServiceImplTest
    : public BackgroundSyncServiceImplTestHarness {
 public:
  PeriodicBackgroundSyncServiceImplTest() = default;

  void SetUp() override {
    BackgroundSyncServiceImplTestHarness::SetUp();
    CreatePeriodicBackgroundSyncServiceImpl();
  }
  void TearDown() override {
    periodic_sync_service_impl_.reset();
    BackgroundSyncServiceImplTestHarness::TearDown();
  }

 protected:
  void CreatePeriodicBackgroundSyncServiceImpl() {
    render_process_host_ =
        std::make_unique<MockRenderProcessHost>(browser_context());
    periodic_sync_service_impl_ =
        std::make_unique<PeriodicBackgroundSyncServiceImpl>(
            background_sync_context_,
            blink::StorageKey::CreateFirstParty(
                url::Origin::Create(GURL(kServiceWorkerOrigin))),
            render_process_host_.get());
  }

  // Helpers for testing *BackgroundSyncServiceImpl methods
  void RegisterPeriodicSync(
      blink::mojom::SyncRegistrationOptionsPtr sync,
      blink::mojom::PeriodicBackgroundSyncService::RegisterCallback callback) {
    periodic_sync_service_impl_->Register(std::move(sync), sw_registration_id_,
                                          std::move(callback));
    base::RunLoop().RunUntilIdle();
  }

  void UnregisterPeriodicSync(
      const std::string& tag,
      blink::mojom::PeriodicBackgroundSyncService::UnregisterCallback
          callback) {
    periodic_sync_service_impl_->Unregister(sw_registration_id_, tag,
                                            std::move(callback));
    base::RunLoop().RunUntilIdle();
  }

  void GetPeriodicSyncRegistrations(
      blink::mojom::PeriodicBackgroundSyncService::GetRegistrationsCallback
          callback) {
    periodic_sync_service_impl_->GetRegistrations(sw_registration_id_,
                                                  std::move(callback));
    base::RunLoop().RunUntilIdle();
  }

  RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<MockRenderProcessHost> render_process_host_;
  std::unique_ptr<PeriodicBackgroundSyncServiceImpl>
      periodic_sync_service_impl_;
};

// Tests

TEST_F(PeriodicBackgroundSyncServiceImplTest, RegisterPeriodicSync) {
  bool called = false;
  blink::mojom::BackgroundSyncError error;
  blink::mojom::SyncRegistrationOptionsPtr reg;
  auto to_register = default_sync_registration_.Clone();
  to_register->min_interval = 3600;
  RegisterPeriodicSync(
      std::move(to_register),
      base::BindOnce(&ErrorAndRegistrationCallback, &called, &error, &reg));
  ASSERT_TRUE(called);
  EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, error);
  EXPECT_EQ("", reg->tag);
  EXPECT_EQ(3600, reg->min_interval);
}

TEST_F(PeriodicBackgroundSyncServiceImplTest, RegisterWithInvalidMinInterval) {
  bool called = false;
  blink::mojom::BackgroundSyncError error;
  blink::mojom::SyncRegistrationOptionsPtr reg;
  auto to_register = default_sync_registration_.Clone();
  to_register->min_interval = -1;

  mojo::FakeMessageDispatchContext fake_dispatch_context;
  RegisterPeriodicSync(
      std::move(to_register),
      base::BindOnce(&ErrorAndRegistrationCallback, &called, &error, &reg));
  ASSERT_TRUE(called);
  EXPECT_EQ(mojo_bad_messages_.size(), 1u);
}

TEST_F(PeriodicBackgroundSyncServiceImplTest,
       GetPeriodicSyncRegistrationsNoSyncRegistered) {
  bool called = false;
  blink::mojom::BackgroundSyncError error;
  unsigned long array_size = 0UL;
  GetPeriodicSyncRegistrations(base::BindOnce(&ErrorAndRegistrationListCallback,
                                              &called, &error, &array_size));
  ASSERT_TRUE(called);
  EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, error);
  EXPECT_EQ(0UL, array_size);
}

TEST_F(PeriodicBackgroundSyncServiceImplTest,
       GetPeriodicSyncRegistrationsWithRegisteredSync) {
  {
    bool called = false;
    blink::mojom::BackgroundSyncError error;
    blink::mojom::SyncRegistrationOptionsPtr registered_reg;

    auto to_register = default_sync_registration_.Clone();
    to_register->min_interval = 3600;

    RegisterPeriodicSync(std::move(to_register),
                         base::BindOnce(&ErrorAndRegistrationCallback, &called,
                                        &error, &registered_reg));
    ASSERT_TRUE(called);
    EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, error);
  }

  {
    bool called = false;
    blink::mojom::BackgroundSyncError error;
    unsigned long array_size = 0UL;
    GetPeriodicSyncRegistrations(base::BindOnce(
        &ErrorAndRegistrationListCallback, &called, &error, &array_size));
    ASSERT_TRUE(called);
    EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, error);
    EXPECT_EQ(1UL, array_size);
  }
}

TEST_F(PeriodicBackgroundSyncServiceImplTest, Unregister) {
  {
    bool called = false;
    blink::mojom::BackgroundSyncError error;

    UnregisterPeriodicSync("non_existent",
                           base::BindOnce(&ErrorCallback, &called, &error));
    ASSERT_TRUE(called);
    EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, error);
  }

  {
    bool called = false;
    blink::mojom::BackgroundSyncError error;
    blink::mojom::SyncRegistrationOptionsPtr reg;
    auto to_register = default_sync_registration_.Clone();
    to_register->tag = "shared_tag";
    to_register->min_interval = 3600;
    RegisterPeriodicSync(
        std::move(to_register),
        base::BindOnce(&ErrorAndRegistrationCallback, &called, &error, &reg));
    ASSERT_TRUE(called);
    EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, error);
    EXPECT_EQ("shared_tag", reg->tag);
    EXPECT_EQ(3600, reg->min_interval);
  }
  {
    bool called = false;
    blink::mojom::BackgroundSyncError error;

    UnregisterPeriodicSync("shared_tag",
                           base::BindOnce(&ErrorCallback, &called, &error));
    ASSERT_TRUE(called);
    EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, error);
  }
  {
    bool called = false;
    blink::mojom::BackgroundSyncError error;
    unsigned long array_size = 0UL;
    GetPeriodicSyncRegistrations(base::BindOnce(
        &ErrorAndRegistrationListCallback, &called, &error, &array_size));
    ASSERT_TRUE(called);
    EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, error);
    EXPECT_EQ(0UL, array_size);
  }
}

TEST_F(PeriodicBackgroundSyncServiceImplTest,
       RegisterPeriodicSync_DifferentStorageKey) {
  PeriodicBackgroundSyncServiceImpl service(
      background_sync_context_,
      blink::StorageKey::Create(url::Origin::Create(GURL(kServiceWorkerOrigin)),
                                net::SchemefulSite(GURL("https://other.com")),
                                blink::mojom::AncestorChainBit::kCrossSite),
      render_process_host_.get());

  bool called = false;
  blink::mojom::BackgroundSyncError error;
  blink::mojom::SyncRegistrationOptionsPtr reg;
  auto to_register = default_sync_registration_.Clone();
  to_register->min_interval = 3600;
  service.Register(
      std::move(to_register), sw_registration_id_,
      base::BindOnce(&ErrorAndRegistrationCallback, &called, &error, &reg));
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(called);
  EXPECT_EQ(blink::mojom::BackgroundSyncError::STORAGE, error);
  EXPECT_FALSE(reg);
}

TEST_F(PeriodicBackgroundSyncServiceImplTest,
       GetPeriodicSyncRegistrations_DifferentStorageKey) {
  PeriodicBackgroundSyncServiceImpl service(
      background_sync_context_,
      blink::StorageKey::Create(url::Origin::Create(GURL(kServiceWorkerOrigin)),
                                net::SchemefulSite(GURL("https://other.com")),
                                blink::mojom::AncestorChainBit::kCrossSite),
      render_process_host_.get());

  bool called = false;
  blink::mojom::BackgroundSyncError error;
  unsigned long array_size = 0UL;
  service.GetRegistrations(sw_registration_id_,
                           base::BindOnce(&ErrorAndRegistrationListCallback,
                                          &called, &error, &array_size));
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(called);
  EXPECT_EQ(blink::mojom::BackgroundSyncError::STORAGE, error);
  EXPECT_EQ(0UL, array_size);
}

TEST_F(PeriodicBackgroundSyncServiceImplTest, Unregister_DifferentStorageKey) {
  PeriodicBackgroundSyncServiceImpl service(
      background_sync_context_,
      blink::StorageKey::Create(url::Origin::Create(GURL(kServiceWorkerOrigin)),
                                net::SchemefulSite(GURL("https://other.com")),
                                blink::mojom::AncestorChainBit::kCrossSite),
      render_process_host_.get());

  bool called = false;
  blink::mojom::BackgroundSyncError error;
  service.Unregister(sw_registration_id_, "shared_tag",
                     base::BindOnce(&ErrorCallback, &called, &error));
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(called);
  EXPECT_EQ(blink::mojom::BackgroundSyncError::STORAGE, error);
}

TEST_F(PeriodicBackgroundSyncServiceImplTest,
       CreateForFrameDisconnectsOnDocumentDestroyed) {
  std::unique_ptr<WebContents> web_contents =
      WebContentsTester::CreateTestWebContents(browser_context(), nullptr);
  mojo::Remote<blink::mojom::PeriodicBackgroundSyncService> remote;
  PeriodicBackgroundSyncServiceImpl::CreateForFrame(
      web_contents->GetPrimaryMainFrame(), remote.BindNewPipeAndPassReceiver());
  remote.FlushForTesting();
  EXPECT_TRUE(remote.is_connected());

  web_contents.reset();
  remote.FlushForTesting();
  EXPECT_FALSE(remote.is_connected());
}

TEST_F(PeriodicBackgroundSyncServiceImplTest, DestroyedDocumentRejected) {
  {
    bool called = false;
    blink::mojom::BackgroundSyncError error;
    blink::mojom::SyncRegistrationOptionsPtr reg;
    auto to_register = default_sync_registration_.Clone();
    to_register->tag = "shared_tag";
    to_register->min_interval = 3600;
    RegisterPeriodicSync(
        std::move(to_register),
        base::BindOnce(&ErrorAndRegistrationCallback, &called, &error, &reg));
    ASSERT_TRUE(called);
    EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, error);
  }

  std::unique_ptr<WebContents> web_contents =
      WebContentsTester::CreateTestWebContents(browser_context(), nullptr);
  PeriodicBackgroundSyncServiceImpl service(
      background_sync_context_,
      blink::StorageKey::CreateFirstParty(
          url::Origin::Create(GURL(kServiceWorkerOrigin))),
      render_process_host_.get(),
      web_contents->GetPrimaryMainFrame()->GetWeakDocumentPtr());

  // Succeeds while document is active.
  {
    base::test::TestFuture<
        blink::mojom::BackgroundSyncError,
        std::vector<blink::mojom::SyncRegistrationOptionsPtr>>
        future;
    service.GetRegistrations(sw_registration_id_, future.GetCallback());
    const auto& [error, registrations] = future.Get();
    EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, error);
    EXPECT_EQ(1u, registrations.size());
  }

  web_contents.reset();

  // Rejected after document destruction.
  {
    base::test::TestFuture<
        blink::mojom::BackgroundSyncError,
        std::vector<blink::mojom::SyncRegistrationOptionsPtr>>
        future;
    service.GetRegistrations(sw_registration_id_, future.GetCallback());
    const auto& [error, registrations] = future.Get();
    EXPECT_EQ(blink::mojom::BackgroundSyncError::STORAGE, error);
    EXPECT_TRUE(registrations.empty());
  }
  {
    base::test::TestFuture<blink::mojom::BackgroundSyncError> future;
    service.Unregister(sw_registration_id_, "shared_tag", future.GetCallback());
    EXPECT_EQ(blink::mojom::BackgroundSyncError::STORAGE, future.Get());
  }
  {
    base::test::TestFuture<blink::mojom::BackgroundSyncError,
                           blink::mojom::SyncRegistrationOptionsPtr>
        future;
    auto to_register = default_sync_registration_.Clone();
    to_register->tag = "new_tag";
    to_register->min_interval = 3600;
    service.Register(std::move(to_register), sw_registration_id_,
                     future.GetCallback());
    const auto& [error, reg] = future.Get();
    EXPECT_EQ(blink::mojom::BackgroundSyncError::STORAGE, error);
    EXPECT_FALSE(reg);
  }

  // Original registration is untouched.
  {
    bool called = false;
    blink::mojom::BackgroundSyncError error;
    unsigned long array_size = 0UL;
    GetPeriodicSyncRegistrations(base::BindOnce(
        &ErrorAndRegistrationListCallback, &called, &error, &array_size));
    ASSERT_TRUE(called);
    EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, error);
    EXPECT_EQ(1UL, array_size);
  }
}

TEST_F(PeriodicBackgroundSyncServiceImplTest, RejectedAfterContextShutdown) {
  background_sync_context_->Shutdown();

  bool called = false;
  blink::mojom::BackgroundSyncError error;
  unsigned long array_size = 0UL;
  GetPeriodicSyncRegistrations(base::BindOnce(&ErrorAndRegistrationListCallback,
                                              &called, &error, &array_size));
  EXPECT_TRUE(called);
  EXPECT_EQ(blink::mojom::BackgroundSyncError::STORAGE, error);
  EXPECT_EQ(0UL, array_size);
}

}  // namespace content
