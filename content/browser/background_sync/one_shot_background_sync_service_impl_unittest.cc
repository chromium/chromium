// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/background_sync/one_shot_background_sync_service_impl.h"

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
#include "content/test/test_background_sync_manager.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "net/base/schemeful_site.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {

class OneShotBackgroundSyncServiceImplTest
    : public BackgroundSyncServiceImplTestHarness {
 public:
  OneShotBackgroundSyncServiceImplTest() = default;
  ~OneShotBackgroundSyncServiceImplTest() override = default;

  void SetUp() override {
    BackgroundSyncServiceImplTestHarness::SetUp();
    CreateOneShotBackgroundSyncServiceImpl();
  }

  void TearDown() override {
    one_shot_sync_service_impl_.reset();
    BackgroundSyncServiceImplTestHarness::TearDown();
  }

 protected:
  void CreateOneShotBackgroundSyncServiceImpl() {
    render_process_host_ =
        std::make_unique<MockRenderProcessHost>(browser_context());
    one_shot_sync_service_impl_ =
        std::make_unique<OneShotBackgroundSyncServiceImpl>(
            background_sync_context_,
            blink::StorageKey::CreateFirstParty(
                url::Origin::Create(GURL(kServiceWorkerOrigin))),
            render_process_host_.get());
  }

  // Helpers for testing *BackgroundSyncServiceImpl methods
  void RegisterOneShotSync(
      blink::mojom::SyncRegistrationOptionsPtr sync,
      blink::mojom::OneShotBackgroundSyncService::RegisterCallback callback) {
    one_shot_sync_service_impl_->Register(std::move(sync), sw_registration_id_,
                                          std::move(callback));
    base::RunLoop().RunUntilIdle();
  }

  void GetOneShotSyncRegistrations(
      blink::mojom::OneShotBackgroundSyncService::GetRegistrationsCallback
          callback) {
    one_shot_sync_service_impl_->GetRegistrations(sw_registration_id_,
                                                  std::move(callback));
    base::RunLoop().RunUntilIdle();
  }

  RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<MockRenderProcessHost> render_process_host_;
  std::unique_ptr<OneShotBackgroundSyncServiceImpl> one_shot_sync_service_impl_;
};

// Tests

TEST_F(OneShotBackgroundSyncServiceImplTest, RegisterOneShotSync) {
  bool called = false;
  blink::mojom::BackgroundSyncError error;
  blink::mojom::SyncRegistrationOptionsPtr reg;
  RegisterOneShotSync(
      default_sync_registration_.Clone(),
      base::BindOnce(&ErrorAndRegistrationCallback, &called, &error, &reg));
  ASSERT_TRUE(called);
  EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, error);
  EXPECT_EQ("", reg->tag);
}

TEST_F(OneShotBackgroundSyncServiceImplTest, RegisterWithInvalidOptions) {
  bool called = false;
  blink::mojom::BackgroundSyncError error;
  blink::mojom::SyncRegistrationOptionsPtr reg;
  auto to_register = default_sync_registration_.Clone();
  to_register->min_interval = 3600;

  mojo::FakeMessageDispatchContext fake_dispatch_context;
  RegisterOneShotSync(
      std::move(to_register),
      base::BindOnce(&ErrorAndRegistrationCallback, &called, &error, &reg));
  ASSERT_TRUE(called);
  EXPECT_EQ(mojo_bad_messages_.size(), 1u);
}

TEST_F(OneShotBackgroundSyncServiceImplTest,
       GetOneShotSyncRegistrationsNoSyncRegistered) {
  bool called = false;
  blink::mojom::BackgroundSyncError error;
  unsigned long array_size = 0UL;
  GetOneShotSyncRegistrations(base::BindOnce(&ErrorAndRegistrationListCallback,
                                             &called, &error, &array_size));
  ASSERT_TRUE(called);
  EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, error);
  EXPECT_EQ(0UL, array_size);
}

TEST_F(OneShotBackgroundSyncServiceImplTest,
       GetOneShotSyncRegistrationsWithRegisteredSync) {
  bool register_called = false;
  bool get_registrations_called = false;
  blink::mojom::BackgroundSyncError register_error;
  blink::mojom::BackgroundSyncError get_registrations_error;
  blink::mojom::SyncRegistrationOptionsPtr registered_reg;
  unsigned long array_size = 0UL;
  RegisterOneShotSync(
      default_sync_registration_.Clone(),
      base::BindOnce(&ErrorAndRegistrationCallback, &register_called,
                     &register_error, &registered_reg));
  ASSERT_TRUE(register_called);
  EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, register_error);
  GetOneShotSyncRegistrations(base::BindOnce(
      &ErrorAndRegistrationListCallback, &get_registrations_called,
      &get_registrations_error, &array_size));
  ASSERT_TRUE(get_registrations_called);
  EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, get_registrations_error);
  EXPECT_EQ(1UL, array_size);
}

TEST_F(OneShotBackgroundSyncServiceImplTest,
       RegisterOneShotSync_DifferentStorageKey) {
  OneShotBackgroundSyncServiceImpl service(
      background_sync_context_,
      blink::StorageKey::Create(url::Origin::Create(GURL(kServiceWorkerOrigin)),
                                net::SchemefulSite(GURL("https://other.com")),
                                blink::mojom::AncestorChainBit::kCrossSite),
      render_process_host_.get());

  bool called = false;
  blink::mojom::BackgroundSyncError error;
  blink::mojom::SyncRegistrationOptionsPtr reg;
  service.Register(
      default_sync_registration_.Clone(), sw_registration_id_,
      base::BindOnce(&ErrorAndRegistrationCallback, &called, &error, &reg));
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(called);
  EXPECT_EQ(blink::mojom::BackgroundSyncError::STORAGE, error);
  EXPECT_FALSE(reg);
}

TEST_F(OneShotBackgroundSyncServiceImplTest,
       GetOneShotSyncRegistrations_DifferentStorageKey) {
  OneShotBackgroundSyncServiceImpl service(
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

TEST_F(OneShotBackgroundSyncServiceImplTest,
       DidResolveRegistration_DifferentStorageKey) {
  OneShotBackgroundSyncServiceImpl service(
      background_sync_context_,
      blink::StorageKey::Create(url::Origin::Create(GURL(kServiceWorkerOrigin)),
                                net::SchemefulSite(GURL("https://other.com")),
                                blink::mojom::AncestorChainBit::kCrossSite),
      render_process_host_.get());

  auto registration_info = blink::mojom::BackgroundSyncRegistrationInfo::New(
      sw_registration_id_, "sample_tag",
      blink::mojom::BackgroundSyncType::ONE_SHOT);
  service.DidResolveRegistration(std::move(registration_info));
  base::RunLoop().RunUntilIdle();
}

TEST_F(OneShotBackgroundSyncServiceImplTest,
       CreateForFrameDisconnectsOnDocumentDestroyed) {
  std::unique_ptr<WebContents> web_contents =
      WebContentsTester::CreateTestWebContents(browser_context(), nullptr);
  mojo::Remote<blink::mojom::OneShotBackgroundSyncService> remote;
  OneShotBackgroundSyncServiceImpl::CreateForFrame(
      web_contents->GetPrimaryMainFrame(), remote.BindNewPipeAndPassReceiver());
  remote.FlushForTesting();
  EXPECT_TRUE(remote.is_connected());

  web_contents.reset();
  remote.FlushForTesting();
  EXPECT_FALSE(remote.is_connected());
}

TEST_F(OneShotBackgroundSyncServiceImplTest, DestroyedDocumentRejected) {
  bool register_called = false;
  blink::mojom::BackgroundSyncError register_error;
  blink::mojom::SyncRegistrationOptionsPtr registered_reg;
  auto initial = default_sync_registration_.Clone();
  initial->tag = "sample_tag";
  RegisterOneShotSync(
      std::move(initial),
      base::BindOnce(&ErrorAndRegistrationCallback, &register_called,
                     &register_error, &registered_reg));
  ASSERT_TRUE(register_called);
  EXPECT_EQ(blink::mojom::BackgroundSyncError::NONE, register_error);

  std::unique_ptr<WebContents> web_contents =
      WebContentsTester::CreateTestWebContents(browser_context(), nullptr);
  OneShotBackgroundSyncServiceImpl service(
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
    base::test::TestFuture<blink::mojom::BackgroundSyncError,
                           blink::mojom::SyncRegistrationOptionsPtr>
        future;
    auto to_register = default_sync_registration_.Clone();
    to_register->tag = "new_tag";
    service.Register(std::move(to_register), sw_registration_id_,
                     future.GetCallback());
    const auto& [error, reg] = future.Get();
    EXPECT_EQ(blink::mojom::BackgroundSyncError::STORAGE, error);
    EXPECT_FALSE(reg);
  }
  {
    service.DidResolveRegistration(
        blink::mojom::BackgroundSyncRegistrationInfo::New(
            sw_registration_id_, "sample_tag",
            blink::mojom::BackgroundSyncType::ONE_SHOT));

    base::test::TestFuture<
        BackgroundSyncStatus,
        std::vector<std::unique_ptr<BackgroundSyncRegistration>>>
        future;
    background_sync_context_->background_sync_manager()
        ->GetOneShotSyncRegistrations(sw_registration_id_,
                                      future.GetCallback());
    const auto& [status, registrations] = future.Get();
    ASSERT_EQ(BACKGROUND_SYNC_STATUS_OK, status);
    ASSERT_EQ(1u, registrations.size());
    EXPECT_FALSE(registrations[0]->resolved());
  }
}

TEST_F(OneShotBackgroundSyncServiceImplTest, RejectedAfterContextShutdown) {
  background_sync_context_->Shutdown();

  bool called = false;
  blink::mojom::BackgroundSyncError error;
  unsigned long array_size = 0UL;
  GetOneShotSyncRegistrations(base::BindOnce(&ErrorAndRegistrationListCallback,
                                             &called, &error, &array_size));
  EXPECT_TRUE(called);
  EXPECT_EQ(blink::mojom::BackgroundSyncError::STORAGE, error);
  EXPECT_EQ(0UL, array_size);
}

TEST_F(OneShotBackgroundSyncServiceImplTest,
       InFlightRequestCompletesWithErrorOnContextShutdown) {
  std::unique_ptr<WebContents> web_contents =
      WebContentsTester::CreateTestWebContents(browser_context(), nullptr);
  mojo::Remote<blink::mojom::OneShotBackgroundSyncService> remote;
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<OneShotBackgroundSyncServiceImpl>(
          background_sync_context_,
          blink::StorageKey::CreateFirstParty(
              url::Origin::Create(GURL(kServiceWorkerOrigin))),
          render_process_host_.get(),
          web_contents->GetPrimaryMainFrame()->GetWeakDocumentPtr()),
      remote.BindNewPipeAndPassReceiver());

  // Pause backend storage writes so Register stays in flight and a follow-up
  // GetRegistrations stays queued in BackgroundSyncOpScheduler.
  auto* manager = static_cast<TestBackgroundSyncManager*>(
      background_sync_context_->background_sync_manager());
  manager->set_delay_backend(true);

  base::test::TestFuture<blink::mojom::BackgroundSyncError,
                         blink::mojom::SyncRegistrationOptionsPtr>
      register_future;
  remote->Register(default_sync_registration_.Clone(), sw_registration_id_,
                   register_future.GetCallback());

  base::test::TestFuture<blink::mojom::BackgroundSyncError,
                         std::vector<blink::mojom::SyncRegistrationOptionsPtr>>
      get_future;
  remote->GetRegistrations(sw_registration_id_, get_future.GetCallback());
  remote.FlushForTesting();

  // Shut down the context while both operations are pending and the Mojo
  // receiver is still open. Both callbacks must run with STORAGE rather than
  // being dropped.
  background_sync_context_->Shutdown();

  EXPECT_EQ(blink::mojom::BackgroundSyncError::STORAGE,
            register_future.Get<0>());
  EXPECT_FALSE(register_future.Get<1>());
  EXPECT_EQ(blink::mojom::BackgroundSyncError::STORAGE, get_future.Get<0>());
  EXPECT_TRUE(get_future.Get<1>().empty());
}

}  // namespace content
