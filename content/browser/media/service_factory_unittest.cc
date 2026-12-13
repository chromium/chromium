// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/media/service_factory.h"

#include <memory>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "content/public/common/cdm_info.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "media/cdm/cdm_type.h"
#include "media/mojo/mojom/cdm_service.mojom.h"
#include "media/mojo/mojom/content_decryption_module.mojom.h"
#include "media/mojo/mojom/frame_interface_factory.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace content {

namespace {

constexpr media::CdmType kTestCdmTypeA{0x0123456789abcdefull,
                                       0xfedcba9876543210ull};
constexpr media::CdmType kTestCdmTypeB{0x1111111111111111ull,
                                       0x2222222222222222ull};
constexpr char kSiteA[] = "https://a.test/";
constexpr char kSiteB[] = "https://b.test/";
// Matches `kServiceIdleTimeout` in service_factory.cc.
constexpr base::TimeDelta kServiceIdleTimeout = base::Seconds(5);

CdmInfo MakeTestCdmInfo(const media::CdmType& cdm_type = kTestCdmTypeA) {
  return CdmInfo("org.example.keysystem", CdmInfo::Robustness::kSoftwareSecure,
                 std::nullopt, /*supports_sub_key_systems=*/false, "Test CDM",
                 cdm_type, base::FilePath(FILE_PATH_LITERAL("/test/cdm")));
}

// Minimal in-process `CdmService` fake. Drops incoming `CdmFactory` receivers
// so no sub-interface keeps the service from going idle.
class FakeCdmService : public media::mojom::CdmService {
 public:
  void Bind(mojo::PendingReceiver<media::mojom::CdmService> receiver) {
    receiver_.Bind(std::move(receiver));
  }
  void Reset() { receiver_.reset(); }

  // media::mojom::CdmService:
  void CreateCdmFactory(mojo::PendingReceiver<media::mojom::CdmFactory> factory,
                        mojo::PendingRemote<media::mojom::FrameInterfaceFactory>
                            frame_interfaces) override {
    create_factory_called_.SetValue();
  }

  [[nodiscard]] bool WaitForCreateCdmFactory() {
    return create_factory_called_.Wait();
  }

 private:
  base::test::TestFuture<void> create_factory_called_;
  mojo::Receiver<media::mojom::CdmService> receiver_{this};
};

// In-process stand-in for a launched CDM utility process. Tracks when
// `GetService()` completes and when the broker pipe disconnects (which signals
// cache eviction, since `ServiceMap` drops the broker and service remotes
// together).
class FakeCdmServiceBroker : public media::mojom::CdmServiceBroker {
 public:
  explicit FakeCdmServiceBroker(
      mojo::PendingReceiver<media::mojom::CdmServiceBroker> receiver)
      : receiver_(this, std::move(receiver)) {
    receiver_.set_disconnect_handler(disconnected_.GetCallback());
  }

  // media::mojom::CdmServiceBroker:
#if BUILDFLAG(IS_MAC)
  void GetService(
      const base::FilePath& cdm_path,
      mojo::PendingRemote<media::mojom::SeatbeltExtensionTokenProvider>
          token_provider,
      mojo::PendingReceiver<media::mojom::CdmService> receiver) override {
    service_.Bind(std::move(receiver));
    connected_.SetValue();
  }
#else
  void GetService(
      const base::FilePath& cdm_path,
      mojo::PendingReceiver<media::mojom::CdmService> receiver) override {
    service_.Bind(std::move(receiver));
    connected_.SetValue();
  }
#endif  // BUILDFLAG(IS_MAC)

  [[nodiscard]] bool WaitForConnected() { return connected_.Wait(); }
  [[nodiscard]] bool WaitForCreateCdmFactory() {
    return service_.WaitForCreateCdmFactory();
  }
  [[nodiscard]] bool WaitForDisconnected() { return disconnected_.Wait(); }
  void FlushForTesting() { receiver_.FlushForTesting(); }
  void SimulateServiceDisconnect() { service_.Reset(); }
  bool is_connected() const {
    return connected_.IsReady() && !disconnected_.IsReady();
  }

 private:
  base::test::TestFuture<void> connected_;
  base::test::TestFuture<void> disconnected_;
  FakeCdmService service_;
  mojo::Receiver<media::mojom::CdmServiceBroker> receiver_;
};

}  // namespace

class ServiceFactoryTest : public testing::Test {
 protected:
  void BindBroker(
      mojo::PendingReceiver<media::mojom::CdmServiceBroker> receiver) {
    brokers_.push_back(
        std::make_unique<FakeCdmServiceBroker>(std::move(receiver)));
  }

  // `MOCK_TIME` prevents the 5 s idle timeout from firing unexpectedly on slow
  // bots and lets tests fast-forward it deterministically. Tearing down the
  // task environment also clears the `SequenceLocalStorageSlot` between tests.
  BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  // One entry per intercepted `CdmServiceBroker` launch, in launch order.
  std::vector<std::unique_ptr<FakeCdmServiceBroker>> brokers_;

  // Declared after `task_environment_` (needs `BrowserThread::UI`) and
  // `brokers_` so the override is restored before teardown.
  base::AutoReset<CdmServiceBrokerBinder> binder_override_ =
      OverrideCdmServiceBrokerBinderForTesting(
          base::BindRepeating(&ServiceFactoryTest::BindBroker,
                              base::Unretained(this)));
};

// Verifies services are isolated by (CdmType, BrowserContext, site), including
// the null global BrowserContext, and reused on repeat lookups.
TEST_F(ServiceFactoryTest, DistinctKeysGetDistinctServices) {
  TestBrowserContext context_1;
  TestBrowserContext context_2;
  const CdmInfo cdm_info_a = MakeTestCdmInfo(kTestCdmTypeA);
  const CdmInfo cdm_info_b = MakeTestCdmInfo(kTestCdmTypeB);
  const GURL site_a(kSiteA);
  const GURL site_b(kSiteB);

  auto& service_1a = GetCdmService(&context_1, site_a, cdm_info_a);
  auto& service_1b = GetCdmService(&context_1, site_b, cdm_info_a);
  auto& service_1a_other_cdm = GetCdmService(&context_1, site_a, cdm_info_b);
  auto& service_2a = GetCdmService(&context_2, site_a, cdm_info_a);
  auto& service_global = GetCdmService(nullptr, site_a, cdm_info_a);
  ASSERT_EQ(brokers_.size(), 5u);

  EXPECT_NE(&service_1a, &service_1b);
  EXPECT_NE(&service_1a, &service_1a_other_cdm);
  EXPECT_NE(&service_1a, &service_2a);
  EXPECT_NE(&service_1a, &service_global);
  EXPECT_NE(&service_2a, &service_global);

  // Repeated lookup for the same key reuses the cached service.
  EXPECT_EQ(&GetCdmService(&context_1, site_a, cdm_info_a), &service_1a);
  EXPECT_EQ(brokers_.size(), 5u);
}

// Verifies a new BrowserContext cannot collide with a destroyed one's cached
// service (no pointer-reuse ABA) while the old entry is still waiting to idle.
TEST_F(ServiceFactoryTest, NewBrowserContextDoesNotReuseDestroyedContext) {
  const CdmInfo cdm_info = MakeTestCdmInfo();
  const GURL site_a(kSiteA);

  auto context_1 = std::make_unique<TestBrowserContext>();
  GetCdmService(context_1.get(), site_a, cdm_info);
  ASSERT_EQ(brokers_.size(), 1u);
  ASSERT_TRUE(brokers_[0]->WaitForConnected());

  // Destroy `context_1` before the idle timeout expires. A newly created
  // `BrowserContext` has a distinct `UniqueToken()` and must not reuse the
  // cached service even if allocated at the same address.
  context_1.reset();

  auto context_2 = std::make_unique<TestBrowserContext>();
  GetCdmService(context_2.get(), site_a, cdm_info);
  ASSERT_EQ(brokers_.size(), 2u);
  ASSERT_TRUE(brokers_[1]->WaitForConnected());
  // The old entry remains alive until idle eviction, distinct from the new one.
  EXPECT_TRUE(brokers_[0]->is_connected());
  EXPECT_TRUE(brokers_[1]->is_connected());
}

// Verifies an idle service is evicted after `kServiceIdleTimeout`, including
// when its `BrowserContext` has already been destroyed.
TEST_F(ServiceFactoryTest, IdleTimeoutEvictsService) {
  const CdmInfo cdm_info = MakeTestCdmInfo();
  const GURL site_a(kSiteA);

  auto context = std::make_unique<TestBrowserContext>();
  auto& service = GetCdmService(context.get(), site_a, cdm_info);
  ASSERT_EQ(brokers_.size(), 1u);
  ASSERT_TRUE(brokers_[0]->WaitForConnected());

  // Mojo's idle handler only arms after at least one interface message is
  // dispatched (and any bound sub-interfaces are released).
  mojo::Remote<media::mojom::CdmFactory> cdm_factory;
  mojo::PendingRemote<media::mojom::FrameInterfaceFactory> frame_interfaces;
  std::ignore = frame_interfaces.InitWithNewPipeAndPassReceiver();
  service.CreateCdmFactory(cdm_factory.BindNewPipeAndPassReceiver(),
                           std::move(frame_interfaces));
  ASSERT_TRUE(brokers_[0]->WaitForCreateCdmFactory());
  cdm_factory.reset();

  // Eviction after `context` is destroyed must also succeed safely.
  // Note: `service` dangles once evicted and must not be used.
  context.reset();
  task_environment_.FastForwardBy(kServiceIdleTimeout);
  EXPECT_TRUE(brokers_[0]->WaitForDisconnected());
}

// Verifies a service-side disconnect (e.g., utility process crash) evicts the
// cached entry so the next lookup launches a fresh service.
TEST_F(ServiceFactoryTest, ServiceDisconnectEvictsEntry) {
  TestBrowserContext context;
  const CdmInfo cdm_info = MakeTestCdmInfo();
  const GURL site_a(kSiteA);

  GetCdmService(&context, site_a, cdm_info);
  ASSERT_EQ(brokers_.size(), 1u);
  ASSERT_TRUE(brokers_[0]->WaitForConnected());

  // Dropping the `CdmService` pipe triggers the disconnect handler, which
  // erases the map entry and closes the broker pipe as well.
  brokers_[0]->SimulateServiceDisconnect();
  EXPECT_TRUE(brokers_[0]->WaitForDisconnected());

  // Next lookup launches a fresh service.
  GetCdmService(&context, site_a, cdm_info);
  EXPECT_EQ(brokers_.size(), 2u);
}

// Verifies `ResetCdmService()` safely no-ops for missing keys and only drops
// the matching cached entry.
TEST_F(ServiceFactoryTest, ResetCdmService) {
  TestBrowserContext context;
  const CdmInfo cdm_info = MakeTestCdmInfo();
  const GURL site_a(kSiteA);
  const GURL site_b(kSiteB);

  // Calling ResetCdmService before any service exists is a safe no-op.
  ResetCdmService(&context, site_a, kTestCdmTypeA);
  ResetCdmService(nullptr, site_a, kTestCdmTypeA);
  EXPECT_TRUE(brokers_.empty());

  // Resetting a non-matching key leaves existing entries intact.
  GetCdmService(&context, site_a, cdm_info);
  ASSERT_EQ(brokers_.size(), 1u);
  ASSERT_TRUE(brokers_[0]->WaitForConnected());

  ResetCdmService(&context, site_b, kTestCdmTypeA);
  brokers_[0]->FlushForTesting();
  EXPECT_TRUE(brokers_[0]->is_connected());

  // Resetting the matching key drops the cached service.
  ResetCdmService(&context, site_a, kTestCdmTypeA);
  EXPECT_TRUE(brokers_[0]->WaitForDisconnected());
}

// Verifies global (null `BrowserContext`) lookups cache, reset, and relaunch.
TEST_F(ServiceFactoryTest, NullBrowserContext) {
  const CdmInfo cdm_info = MakeTestCdmInfo();

  auto& service = GetCdmService(nullptr, GURL(), cdm_info);
  ASSERT_EQ(brokers_.size(), 1u);
  EXPECT_EQ(&GetCdmService(nullptr, GURL(), cdm_info), &service);
  EXPECT_EQ(brokers_.size(), 1u);
  ASSERT_TRUE(brokers_[0]->WaitForConnected());

  // Note: `service` dangles after ResetCdmService() and must not be used.
  ResetCdmService(nullptr, GURL(), kTestCdmTypeA);
  EXPECT_TRUE(brokers_[0]->WaitForDisconnected());

  GetCdmService(nullptr, GURL(), cdm_info);
  EXPECT_EQ(brokers_.size(), 2u);
}

}  // namespace content
