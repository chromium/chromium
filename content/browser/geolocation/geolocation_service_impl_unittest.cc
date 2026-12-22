// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/geolocation/geolocation_service_impl.h"

#include <memory>
#include <optional>
#include <string>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_utils.h"
#include "components/content_settings/core/common/features.h"
#include "content/browser/permissions/permission_controller_impl.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/browser_plugin_guest_delegate.h"
#include "content/public/browser/device_service.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_request_description.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/common/content_features.h"
#include "content/public/test/mock_permission_manager.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/test/test_render_frame_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/device/public/cpp/test/scoped_geolocation_overrider.h"
#include "services/device/public/mojom/geolocation.mojom.h"
#include "services/device/public/mojom/geolocation_context.mojom.h"
#include "services/device/public/mojom/geoposition.mojom.h"
#include "services/network/public/cpp/permissions_policy/origin_with_possible_wildcards.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"
#include "url/origin.h"

namespace content {
namespace {

using ::base::test::TestFuture;
using ::blink::mojom::GeolocationService;
using ::blink::mojom::PermissionStatus;
using ::device::mojom::Geolocation;
using ::device::mojom::GeopositionPtr;
using ::device::mojom::GeopositionResultPtr;

using PermissionCallback =
    base::OnceCallback<void(const std::vector<PermissionResult>&)>;

double kMockLatitude = 1.0;
double kMockLongitude = 10.0;

PermissionResult MakePreciseGrantedPermissionResult() {
  return PermissionResult(
      PermissionStatus::GRANTED, PermissionStatusSource::UNSPECIFIED,
      base::FeatureList::IsEnabled(
          content_settings::features::kApproximateGeolocationPermission)
          ? std::make_optional(
                GeolocationSetting{.approximate = PermissionOption::kAllowed,
                                   .precise = PermissionOption::kAllowed})
          : std::nullopt);
}

class TestPermissionManager : public MockPermissionManager {
 public:
  TestPermissionManager() = default;
  ~TestPermissionManager() override = default;

  void RequestPermissionsFromCurrentDocument(
      RenderFrameHost* render_frame_host,
      const PermissionRequestDescription& request_description,
      base::OnceCallback<void(const std::vector<content::PermissionResult>&)>
          callback) override {
    ASSERT_EQ(request_description.permissions.size(), 1u);
    EXPECT_EQ(blink::PermissionDescriptorToPermissionType(
                  request_description.permissions[0]),
              expected_permission_type_);
    EXPECT_TRUE(request_description.user_gesture);
    ++request_count_;
    request_callback_.Run(std::move(callback));
  }

  int request_count() const { return request_count_; }

  void SetRequestCallback(
      base::RepeatingCallback<void(PermissionCallback)> request_callback) {
    request_callback_ = std::move(request_callback);
  }

  void SetExpectedPermissionType(blink::PermissionType type) {
    expected_permission_type_ = type;
  }

  void OnPermissionStatusChangeSubscriptionAdded(
      PermissionController::SubscriptionId subscription_id) override {
    last_subscription_id_ = subscription_id;
  }

  PermissionResultSubscription* last_subscription() {
    return subscriptions() ? subscriptions()->Lookup(last_subscription_id_)
                           : nullptr;
  }

 private:
  base::RepeatingCallback<void(PermissionCallback)> request_callback_;
  blink::PermissionType expected_permission_type_ =
      blink::PermissionType::GEOLOCATION;
  PermissionController::SubscriptionId last_subscription_id_;
  int request_count_ = 0;
};

class TestGuestDelegate : public BrowserPluginGuestDelegate {
 public:
  explicit TestGuestDelegate(WebContents* owner_web_contents)
      : owner_web_contents_(owner_web_contents) {}

  WebContents* GetOwnerWebContents() override { return owner_web_contents_; }

  RenderFrameHost* GetProspectiveOuterDocument() override {
    return owner_web_contents_->GetPrimaryMainFrame();
  }

  base::WeakPtr<BrowserPluginGuestDelegate> GetGuestDelegateWeakPtr() override {
    return weak_factory_.GetWeakPtr();
  }

 private:
  raw_ptr<WebContents> owner_web_contents_;
  base::WeakPtrFactory<TestGuestDelegate> weak_factory_{this};
};

class GeolocationServiceTestBase : public RenderViewHostImplTestHarness {
 public:
  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();
    NavigateAndCommit(GURL("https://www.google.com/maps"));
    static_cast<TestBrowserContext*>(GetBrowserContext())
        ->SetPermissionControllerDelegate(
            std::make_unique<TestPermissionManager>());

    geolocation_overrider_ =
        std::make_unique<device::ScopedGeolocationOverrider>(kMockLatitude,
                                                             kMockLongitude);
    GetDeviceService().BindGeolocationContext(
        context_.BindNewPipeAndPassReceiver());
  }

  void TearDown() override {
    embedded_rfh_ = nullptr;
    service_remote_.reset();
    context_.reset();
    RenderViewHostImplTestHarness::TearDown();
    geolocation_overrider_.reset();
  }

  void CreateEmbeddedFrameAndGeolocationService(
      bool allow_via_permissions_policy) {
    const GURL kEmbeddedUrl("https://embeddables.com/someframe");
    network::ParsedPermissionsPolicy frame_policy = {};
    if (allow_via_permissions_policy) {
      frame_policy.push_back(
          {network::mojom::PermissionsPolicyFeature::kGeolocation,
           std::vector{*network::OriginWithPossibleWildcards::FromOrigin(
               url::Origin::Create(kEmbeddedUrl))},
           /*self_if_matches=*/std::nullopt,
           /*matches_all_origins=*/false,
           /*matches_opaque_src=*/false});
    }
    RenderFrameHost* embedded_rfh =
        RenderFrameHostTester::For(main_rfh())
            ->AppendChildWithPolicy("", frame_policy);
    RenderFrameHostTester::For(embedded_rfh)->InitializeRenderFrameIfNeeded();
    auto navigation_simulator = NavigationSimulator::CreateRendererInitiated(
        kEmbeddedUrl, embedded_rfh);
    navigation_simulator->Commit();
    embedded_rfh = navigation_simulator->GetFinalRenderFrameHost();
    embedded_rfh_ = embedded_rfh;
    GeolocationServiceImpl::GetOrCreateForCurrentDocument(embedded_rfh)
        ->Bind(service_remote_.BindNewPipeAndPassReceiver());
  }

  RenderFrameHost* CreateInitialEmptyChildFrame(const GURL& allowed_url) {
    network::ParsedPermissionsPolicy frame_policy = {
        {network::mojom::PermissionsPolicyFeature::kGeolocation,
         std::vector{*network::OriginWithPossibleWildcards::FromOrigin(
                         main_rfh()->GetLastCommittedOrigin()),
                     *network::OriginWithPossibleWildcards::FromOrigin(
                         url::Origin::Create(allowed_url))},
         /*self_if_matches=*/std::nullopt,
         /*matches_all_origins=*/false,
         /*matches_opaque_src=*/false}};
    RenderFrameHost* child_rfh = RenderFrameHostTester::For(main_rfh())
                                     ->AppendChildWithPolicy("", frame_policy);
    RenderFrameHostTester::For(child_rfh)->InitializeRenderFrameIfNeeded();
    return child_rfh;
  }

  RenderFrameHost* embedded_rfh() { return embedded_rfh_; }

  mojo::Remote<blink::mojom::GeolocationService>& service_remote() {
    return service_remote_;
  }

  TestPermissionManager* permission_manager() {
    return static_cast<TestPermissionManager*>(
        GetBrowserContext()->GetPermissionControllerDelegate());
  }

  device::ScopedGeolocationOverrider* geolocation_overrider() {
    return geolocation_overrider_.get();
  }

 private:
  std::unique_ptr<device::ScopedGeolocationOverrider> geolocation_overrider_;
  raw_ptr<RenderFrameHost> embedded_rfh_ = nullptr;
  mojo::Remote<blink::mojom::GeolocationService> service_remote_;
  mojo::Remote<device::mojom::GeolocationContext> context_;
};

class ApproximatePermissionGeolocationServiceTest
    : public GeolocationServiceTestBase {
 private:
  base::test::ScopedFeatureList feature_list_{
      content_settings::features::kApproximateGeolocationPermission};
};

class GeolocationServiceTest : public base::test::WithFeatureOverride,
                               public GeolocationServiceTestBase {
 public:
  GeolocationServiceTest()
      : base::test::WithFeatureOverride(
            content_settings::features::kApproximateGeolocationPermission) {}

 protected:
  void GrantGeolocationPermission() {
    permission_manager()->SetRequestCallback(
        base::BindRepeating([](PermissionCallback permission_callback) {
          std::move(permission_callback)
              .Run({MakePreciseGrantedPermissionResult()});
        }));
  }

  TestWebContents* AttachGuestWebContents(WebContentsImpl* outer_web_contents,
                                          RenderFrameHost* outer_rfh,
                                          const std::string& partition_domain,
                                          const GURL& url) {
    const StoragePartitionConfig kGuestPartitionConfig =
        StoragePartitionConfig::Create(GetBrowserContext(), partition_domain,
                                       "test-partition", /*in_memory=*/true);
    std::unique_ptr<TestWebContents> guest_web_contents =
        TestWebContents::Create(
            GetBrowserContext(),
            SiteInstance::CreateForGuest(GetBrowserContext(),
                                         kGuestPartitionConfig));
    TestWebContents* guest_contents_ptr = guest_web_contents.get();
    NavigationSimulator::NavigateAndCommitFromBrowser(guest_contents_ptr, url);
    TestRenderFrameHost* placeholder =
        static_cast<TestRenderFrameHost*>(outer_rfh)->AppendChild(
            partition_domain);
    outer_web_contents->AttachInnerWebContents(
        std::move(guest_web_contents), placeholder, /*is_full_page=*/false);
    return guest_contents_ptr;
  }
};

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(GeolocationServiceTest);

TEST_P(GeolocationServiceTest, PermissionGrantedPolicyViolation) {
  // The embedded frame is not allowed.
  CreateEmbeddedFrameAndGeolocationService(
      /*allow_via_permissions_policy=*/false);

  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback callback) {
        ADD_FAILURE() << "Permissions checked unexpectedly.";
      }));
  mojo::Remote<Geolocation> geolocation;
  service_remote()->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), true,
      blink::mojom::GeolocationAccuracy::kPrecise,
      base::BindOnce([](blink::mojom::PermissionStatus status) {
        EXPECT_EQ(blink::mojom::PermissionStatus::DENIED, status);
      }));
  TestFuture<void> disconnect_future;
  geolocation.set_disconnect_handler(disconnect_future.GetCallback());

  geolocation->QueryNextPosition(
      base::BindOnce([](GeopositionResultPtr result) {
        ADD_FAILURE() << "Position updated unexpectedly";
      }));
  EXPECT_TRUE(disconnect_future.Wait());
}

TEST_P(GeolocationServiceTest, PermissionGrantedSync) {
  CreateEmbeddedFrameAndGeolocationService(
      /*allow_via_permissions_policy=*/true);

  TestFuture<PermissionCallback> permission_request_future;
  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback permission_callback) {
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(
                std::move(permission_callback),
                std::vector{content::PermissionResult(
                    PermissionStatus::GRANTED,
                    PermissionStatusSource::UNSPECIFIED,
                    base::FeatureList::IsEnabled(
                        content_settings::features::
                            kApproximateGeolocationPermission)
                        ? std::make_optional(GeolocationSetting{
                              .approximate = PermissionOption::kAllowed,
                              .precise = PermissionOption::kAllowed})
                        : std::nullopt)}));
      }));
  mojo::Remote<Geolocation> geolocation;
  service_remote()->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), true,
      blink::mojom::GeolocationAccuracy::kPrecise,
      base::BindOnce([](blink::mojom::PermissionStatus status) {
        EXPECT_EQ(blink::mojom::PermissionStatus::GRANTED, status);
      }));

  geolocation.set_disconnect_handler(base::BindOnce(
      [] { ADD_FAILURE() << "Connection error handler called unexpectedly"; }));

  TestFuture<GeopositionResultPtr> result_future;
  geolocation->QueryNextPosition(result_future.GetCallback());
  ASSERT_TRUE(result_future.Get()->is_position());
  const auto& position = *result_future.Get()->get_position();
  EXPECT_DOUBLE_EQ(kMockLatitude, position.latitude);
  EXPECT_DOUBLE_EQ(kMockLongitude, position.longitude);

  // Cross-origin subframes must keep subscribing with the main frame's origin.
  PermissionResultSubscription* subscription =
      permission_manager()->last_subscription();
  ASSERT_TRUE(subscription);
  EXPECT_EQ(GURL("https://www.google.com/"), subscription->requesting_origin);
  EXPECT_EQ(GURL("https://www.google.com/"), subscription->embedding_origin);
}

TEST_P(GeolocationServiceTest, PermissionDeniedSync) {
  CreateEmbeddedFrameAndGeolocationService(
      /*allow_via_permissions_policy=*/true);
  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback callback) {
        std::move(callback).Run(std::vector{content::PermissionResult(
            PermissionStatus::DENIED, PermissionStatusSource::UNSPECIFIED)});
      }));
  mojo::Remote<Geolocation> geolocation;
  service_remote()->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), true,
      blink::mojom::GeolocationAccuracy::kPrecise,
      base::BindOnce([](blink::mojom::PermissionStatus status) {
        EXPECT_EQ(blink::mojom::PermissionStatus::DENIED, status);
      }));

  TestFuture<void> disconnect_future;
  geolocation.set_disconnect_handler(disconnect_future.GetCallback());

  geolocation->QueryNextPosition(
      base::BindOnce([](GeopositionResultPtr result) {
        ADD_FAILURE() << "Position updated unexpectedly";
      }));
  EXPECT_TRUE(disconnect_future.Wait());
}

TEST_P(GeolocationServiceTest, PermissionGrantedAsync) {
  CreateEmbeddedFrameAndGeolocationService(
      /*allow_via_permissions_policy=*/true);
  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback permission_callback) {
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(
                std::move(permission_callback),
                std::vector{content::PermissionResult(
                    PermissionStatus::GRANTED,
                    PermissionStatusSource::UNSPECIFIED,
                    base::FeatureList::IsEnabled(
                        content_settings::features::
                            kApproximateGeolocationPermission)
                        ? std::make_optional(GeolocationSetting{
                              .approximate = PermissionOption::kAllowed,
                              .precise = PermissionOption::kAllowed})
                        : std::nullopt)}));
      }));
  mojo::Remote<Geolocation> geolocation;
  service_remote()->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), true,
      blink::mojom::GeolocationAccuracy::kPrecise,
      base::BindOnce([](blink::mojom::PermissionStatus status) {
        EXPECT_EQ(blink::mojom::PermissionStatus::GRANTED, status);
      }));

  geolocation.set_disconnect_handler(base::BindOnce(
      [] { ADD_FAILURE() << "Connection error handler called unexpectedly"; }));

  TestFuture<GeopositionResultPtr> result_future;
  geolocation->QueryNextPosition(result_future.GetCallback());
  ASSERT_TRUE(result_future.Get()->is_position());
  const auto& position = *result_future.Get()->get_position();
  EXPECT_DOUBLE_EQ(kMockLatitude, position.latitude);
  EXPECT_DOUBLE_EQ(kMockLongitude, position.longitude);
}

TEST_P(GeolocationServiceTest, PermissionDeniedAsync) {
  CreateEmbeddedFrameAndGeolocationService(
      /*allow_via_permissions_policy=*/true);
  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback permission_callback) {
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(std::move(permission_callback),
                           std::vector{content::PermissionResult(
                               PermissionStatus::DENIED,
                               PermissionStatusSource::UNSPECIFIED)}));
      }));
  mojo::Remote<Geolocation> geolocation;
  service_remote()->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), true,
      blink::mojom::GeolocationAccuracy::kPrecise,
      base::BindOnce([](blink::mojom::PermissionStatus status) {
        EXPECT_EQ(blink::mojom::PermissionStatus::DENIED, status);
      }));

  TestFuture<void> disconnect_future;
  geolocation.set_disconnect_handler(disconnect_future.GetCallback());

  geolocation->QueryNextPosition(
      base::BindOnce([](GeopositionResultPtr result) {
        ADD_FAILURE() << "Position updated unexpectedly";
      }));
  EXPECT_TRUE(disconnect_future.Wait());
}

TEST_P(GeolocationServiceTest, ServiceClosedBeforePermissionResponse) {
  CreateEmbeddedFrameAndGeolocationService(
      /*allow_via_permissions_policy=*/true);
  mojo::Remote<Geolocation> geolocation;
  service_remote()->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), true,
      blink::mojom::GeolocationAccuracy::kPrecise,
      base::BindOnce([](blink::mojom::PermissionStatus) {
        ADD_FAILURE() << "PositionStatus received unexpectedly.";
      }));
  // Don't immediately respond to the request.
  permission_manager()->SetRequestCallback(base::DoNothing());

  base::RunLoop loop;
  service_remote().reset();

  geolocation->QueryNextPosition(
      base::BindOnce([](GeopositionResultPtr result) {
        ADD_FAILURE() << "Position updated unexpectedly";
      }));
  loop.RunUntilIdle();
}

TEST_F(ApproximatePermissionGeolocationServiceTest, GrantPrecisePermission) {
  CreateEmbeddedFrameAndGeolocationService(
      /*allow_via_permissions_policy=*/true);
  mojo::Remote<Geolocation> geolocation;
  TestFuture<PermissionStatus> create_geolocation_future;

  service_remote()->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), true,
      blink::mojom::GeolocationAccuracy::kPrecise,
      create_geolocation_future.GetCallback());

  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback permission_callback) {
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(std::move(permission_callback),
                           std::vector{content::PermissionResult(
                               PermissionStatus::GRANTED,
                               PermissionStatusSource::UNSPECIFIED,
                               GeolocationSetting{
                                   .approximate = PermissionOption::kAllowed,
                                   .precise = PermissionOption::kAllowed})}));
      }));

  EXPECT_EQ(PermissionStatus::GRANTED, create_geolocation_future.Get());
}

TEST_F(ApproximatePermissionGeolocationServiceTest,
       GrantApproximatePermission) {
  CreateEmbeddedFrameAndGeolocationService(
      /*allow_via_permissions_policy=*/true);
  mojo::Remote<Geolocation> geolocation;
  TestFuture<PermissionStatus> create_geolocation_future;

  service_remote()->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), true,
      blink::mojom::GeolocationAccuracy::kPrecise,
      create_geolocation_future.GetCallback());

  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback permission_callback) {
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(std::move(permission_callback),
                           std::vector{content::PermissionResult(
                               PermissionStatus::GRANTED,
                               PermissionStatusSource::UNSPECIFIED,
                               GeolocationSetting{
                                   .approximate = PermissionOption::kAllowed,
                                   .precise = PermissionOption::kDenied})}));
      }));

  EXPECT_EQ(PermissionStatus::GRANTED, create_geolocation_future.Get());
}

TEST_F(ApproximatePermissionGeolocationServiceTest, PermissionDenied) {
  CreateEmbeddedFrameAndGeolocationService(
      /*allow_via_permissions_policy=*/true);
  mojo::Remote<Geolocation> geolocation;
  TestFuture<PermissionStatus> create_geolocation_future;

  service_remote()->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), true,
      blink::mojom::GeolocationAccuracy::kPrecise,
      create_geolocation_future.GetCallback());

  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback permission_callback) {
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(std::move(permission_callback),
                           std::vector{content::PermissionResult(
                               PermissionStatus::DENIED,
                               PermissionStatusSource::UNSPECIFIED)}));
      }));

  EXPECT_EQ(PermissionStatus::DENIED, create_geolocation_future.Get());
}

TEST_F(ApproximatePermissionGeolocationServiceTest,
       GrantApproximatePermissionWithApproximateRequest) {
  CreateEmbeddedFrameAndGeolocationService(
      /*allow_via_permissions_policy=*/true);
  mojo::Remote<Geolocation> geolocation;
  TestFuture<PermissionStatus> create_geolocation_future;

  permission_manager()->SetExpectedPermissionType(
      blink::PermissionType::GEOLOCATION_APPROXIMATE);

  service_remote()->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), true,
      blink::mojom::GeolocationAccuracy::kApproximate,
      create_geolocation_future.GetCallback());

  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback permission_callback) {
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(std::move(permission_callback),
                           std::vector{content::PermissionResult(
                               PermissionStatus::GRANTED,
                               PermissionStatusSource::UNSPECIFIED,
                               GeolocationSetting{
                                   .approximate = PermissionOption::kAllowed,
                                   .precise = PermissionOption::kAsk})}));
      }));

  EXPECT_EQ(PermissionStatus::GRANTED, create_geolocation_future.Get());
}

TEST_P(GeolocationServiceTest, BrokerDisconnectDoesNotStopActivityCount) {
  CreateEmbeddedFrameAndGeolocationService(
      /*allow_via_permissions_policy=*/true);

  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback permission_callback) {
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(
                std::move(permission_callback),
                std::vector{content::PermissionResult(
                    PermissionStatus::GRANTED,
                    PermissionStatusSource::UNSPECIFIED,
                    base::FeatureList::IsEnabled(
                        content_settings::features::
                            kApproximateGeolocationPermission)
                        ? std::make_optional(GeolocationSetting{
                              .approximate = PermissionOption::kAllowed,
                              .precise = PermissionOption::kAllowed})
                        : std::nullopt)}));
      }));

  mojo::Remote<Geolocation> geolocation;
  TestFuture<blink::mojom::PermissionStatus> create_geolocation_future;
  service_remote()->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), true,
      blink::mojom::GeolocationAccuracy::kPrecise,
      create_geolocation_future.GetCallback());

  EXPECT_EQ(blink::mojom::PermissionStatus::GRANTED,
            create_geolocation_future.Get());

  WebContentsImpl* web_contents_impl =
      static_cast<WebContentsImpl*>(web_contents());
  EXPECT_TRUE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));

  // Disconnect the broker pipe.
  service_remote().reset();
  base::RunLoop().RunUntilIdle();

  // Security/Privacy Check: Ensure the geolocation capability remains active
  // as long as the data pipe is open, even if the broker pipe is disconnected.
  // This guarantees the location indicator in the UI remains visible while
  // the renderer can still receive updates.
  EXPECT_TRUE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));

  // Close the data pipe.
  geolocation.reset();
  base::RunLoop().RunUntilIdle();

  // Active state should now be false.
  EXPECT_FALSE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));
}

// Initialized before GeolocationServiceTestBase (and its
// BrowserTaskEnvironment) so ScopedFeatureList is mutated before background
// threads start.
struct ScopedDocumentLifetimeFeatures {
  ScopedDocumentLifetimeFeatures() {
    feature_list.InitAndDisableFeature(
        features::kOriginKeyedProcessesByDefault);
  }
  base::test::ScopedFeatureList feature_list;
};

class GeolocationServiceDocumentLifetimeTest
    : public base::test::WithFeatureOverride,
      private ScopedDocumentLifetimeFeatures,
      public GeolocationServiceTestBase {
 public:
  GeolocationServiceDocumentLifetimeTest()
      : base::test::WithFeatureOverride(
            content_settings::features::kApproximateGeolocationPermission) {}
};

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(GeolocationServiceDocumentLifetimeTest);

TEST_P(GeolocationServiceDocumentLifetimeTest,
       StaleReceiverDisconnectedOnSameRfhCrossDocumentNavigation) {
  const GURL kVictimUrl("https://sub.google.com/victim");
  RenderFrameHost* initial_rfh = CreateInitialEmptyChildFrame(kVictimUrl);

  mojo::Remote<GeolocationService> stale_service;
  static_cast<RenderFrameHostImpl*>(initial_rfh)
      ->GetGeolocationService(stale_service.BindNewPipeAndPassReceiver());

  // Negative control: denied on the initial attacker document.
  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback callback) {
        std::move(callback).Run(std::vector{content::PermissionResult(
            PermissionStatus::DENIED, PermissionStatusSource::UNSPECIFIED)});
      }));
  mojo::Remote<Geolocation> initial_geo;
  TestFuture<PermissionStatus> initial_status_future;
  stale_service->CreateGeolocation(initial_geo.BindNewPipeAndPassReceiver(),
                                   true,
                                   blink::mojom::GeolocationAccuracy::kPrecise,
                                   initial_status_future.GetCallback());
  EXPECT_EQ(PermissionStatus::DENIED, initial_status_future.Get());

  TestFuture<void> stale_service_disconnect_future;
  stale_service.set_disconnect_handler(
      stale_service_disconnect_future.GetCallback());

  // Replace the initial empty document with a same-site cross-origin document
  // reusing the same RenderFrameHost.
  auto navigation_simulator =
      NavigationSimulator::CreateRendererInitiated(kVictimUrl, initial_rfh);
  navigation_simulator->Commit();
  RenderFrameHost* final_rfh = navigation_simulator->GetFinalRenderFrameHost();
  ASSERT_EQ(final_rfh, initial_rfh);
  EXPECT_EQ(GeolocationServiceImpl::GetForCurrentDocument(final_rfh), nullptr);

  // Send CreateGeolocation before the client observes the disconnect to ensure
  // in-flight calls on the stale pipe cannot consult permissions or bind a
  // Geolocation endpoint on the newly committed document.
  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback callback) {
        ADD_FAILURE() << "Permissions checked unexpectedly on stale pipe.";
      }));
  mojo::Remote<Geolocation> stale_geo;
  stale_service->CreateGeolocation(
      stale_geo.BindNewPipeAndPassReceiver(), true,
      blink::mojom::GeolocationAccuracy::kPrecise,
      base::BindOnce([](PermissionStatus) {
        ADD_FAILURE() << "CreateGeolocation callback invoked on stale pipe.";
      }));
  TestFuture<void> stale_geo_disconnect_future;
  stale_geo.set_disconnect_handler(stale_geo_disconnect_future.GetCallback());
  EXPECT_TRUE(stale_service_disconnect_future.Wait());
  EXPECT_TRUE(stale_geo_disconnect_future.Wait());

  // A new receiver bound for the committed document works normally.
  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback callback) {
        std::move(callback).Run({MakePreciseGrantedPermissionResult()});
      }));
  mojo::Remote<GeolocationService> fresh_service;
  static_cast<RenderFrameHostImpl*>(final_rfh)->GetGeolocationService(
      fresh_service.BindNewPipeAndPassReceiver());
  mojo::Remote<Geolocation> fresh_geo;
  TestFuture<PermissionStatus> fresh_status_future;
  fresh_service->CreateGeolocation(fresh_geo.BindNewPipeAndPassReceiver(), true,
                                   blink::mojom::GeolocationAccuracy::kPrecise,
                                   fresh_status_future.GetCallback());
  EXPECT_EQ(PermissionStatus::GRANTED, fresh_status_future.Get());
  TestFuture<GeopositionResultPtr> result_future;
  fresh_geo->QueryNextPosition(result_future.GetCallback());
  ASSERT_TRUE(result_future.Get()->is_position());
  EXPECT_DOUBLE_EQ(kMockLatitude,
                   result_future.Get()->get_position()->latitude);
  EXPECT_DOUBLE_EQ(kMockLongitude,
                   result_future.Get()->get_position()->longitude);
}

TEST_P(GeolocationServiceDocumentLifetimeTest,
       InFlightPermissionRequestCancelledOnSameRfhNavigation) {
  const GURL kVictimUrl("https://sub.google.com/victim");
  RenderFrameHost* initial_rfh = CreateInitialEmptyChildFrame(kVictimUrl);

  mojo::Remote<GeolocationService> stale_service;
  static_cast<RenderFrameHostImpl*>(initial_rfh)
      ->GetGeolocationService(stale_service.BindNewPipeAndPassReceiver());

  TestFuture<PermissionCallback> pending_permission_future;
  permission_manager()->SetRequestCallback(
      pending_permission_future.GetRepeatingCallback());

  mojo::Remote<Geolocation> stale_geo;
  TestFuture<void> stale_service_disconnect_future;
  stale_service.set_disconnect_handler(
      stale_service_disconnect_future.GetCallback());

  stale_service->CreateGeolocation(
      stale_geo.BindNewPipeAndPassReceiver(), true,
      blink::mojom::GeolocationAccuracy::kPrecise,
      base::BindOnce([](PermissionStatus) {
        ADD_FAILURE() << "Pending request unexpectedly completed.";
      }));
  TestFuture<void> stale_geo_disconnect_future;
  stale_geo.set_disconnect_handler(stale_geo_disconnect_future.GetCallback());
  PermissionCallback pending_callback = pending_permission_future.Take();

  auto navigation_simulator =
      NavigationSimulator::CreateRendererInitiated(kVictimUrl, initial_rfh);
  navigation_simulator->Commit();
  ASSERT_EQ(navigation_simulator->GetFinalRenderFrameHost(), initial_rfh);

  EXPECT_TRUE(stale_service_disconnect_future.Wait());

  // Resolving the old permission callback after document replacement must drop
  // the bound Geolocation receiver instead of binding or activating geolocation
  // on the new document.
  std::move(pending_callback).Run({MakePreciseGrantedPermissionResult()});
  EXPECT_TRUE(stale_geo_disconnect_future.Wait());
  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  EXPECT_FALSE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));
}

TEST_P(GeolocationServiceDocumentLifetimeTest,
       ActiveProxyStoppedOnSameRfhNavigation) {
  const GURL kVictimUrl("https://sub.google.com/victim");
  RenderFrameHost* initial_rfh = CreateInitialEmptyChildFrame(kVictimUrl);

  mojo::Remote<GeolocationService> service;
  static_cast<RenderFrameHostImpl*>(initial_rfh)
      ->GetGeolocationService(service.BindNewPipeAndPassReceiver());
  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback callback) {
        std::move(callback).Run({MakePreciseGrantedPermissionResult()});
      }));

  mojo::Remote<Geolocation> geolocation;
  TestFuture<PermissionStatus> status_future;
  service->CreateGeolocation(geolocation.BindNewPipeAndPassReceiver(), true,
                             blink::mojom::GeolocationAccuracy::kPrecise,
                             status_future.GetCallback());
  EXPECT_EQ(PermissionStatus::GRANTED, status_future.Get());

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  EXPECT_TRUE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));

  TestFuture<void> geo_disconnect_future;
  geolocation.set_disconnect_handler(geo_disconnect_future.GetCallback());

  auto navigation_simulator =
      NavigationSimulator::CreateRendererInitiated(kVictimUrl, initial_rfh);
  navigation_simulator->Commit();
  ASSERT_EQ(navigation_simulator->GetFinalRenderFrameHost(), initial_rfh);

  EXPECT_TRUE(geo_disconnect_future.Wait());
  EXPECT_FALSE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));
}

TEST_P(GeolocationServiceTest, SameDocumentNavigationPreservesService) {
  CreateEmbeddedFrameAndGeolocationService(
      /*allow_via_permissions_policy=*/true);
  RenderFrameHost* initial_rfh = embedded_rfh();

  service_remote().set_disconnect_handler(base::BindOnce(
      [] { ADD_FAILURE() << "Service disconnected on same-doc navigation."; }));

  auto navigation_simulator = NavigationSimulator::CreateRendererInitiated(
      GURL("https://embeddables.com/someframe#section"), initial_rfh);
  navigation_simulator->CommitSameDocument();
  ASSERT_EQ(navigation_simulator->GetFinalRenderFrameHost(), initial_rfh);

  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback callback) {
        std::move(callback).Run({MakePreciseGrantedPermissionResult()});
      }));

  mojo::Remote<Geolocation> geolocation;
  TestFuture<PermissionStatus> status_future;
  service_remote()->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), true,
      blink::mojom::GeolocationAccuracy::kPrecise, status_future.GetCallback());
  EXPECT_EQ(PermissionStatus::GRANTED, status_future.Get());
  TestFuture<GeopositionResultPtr> result_future;
  geolocation->QueryNextPosition(result_future.GetCallback());
  ASSERT_TRUE(result_future.Get()->is_position());
  EXPECT_DOUBLE_EQ(kMockLatitude,
                   result_future.Get()->get_position()->latitude);
  EXPECT_DOUBLE_EQ(kMockLongitude,
                   result_future.Get()->get_position()->longitude);
}

TEST_P(GeolocationServiceDocumentLifetimeTest,
       RenderFrameDeletedRemovesService) {
  CreateEmbeddedFrameAndGeolocationService(
      /*allow_via_permissions_policy=*/true);
  RenderFrameHost* rfh = embedded_rfh();

  permission_manager()->SetRequestCallback(
      base::BindRepeating([](PermissionCallback callback) {
        std::move(callback).Run({MakePreciseGrantedPermissionResult()});
      }));

  mojo::Remote<Geolocation> geolocation;
  TestFuture<PermissionStatus> status_future;
  service_remote()->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), true,
      blink::mojom::GeolocationAccuracy::kPrecise, status_future.GetCallback());
  EXPECT_EQ(PermissionStatus::GRANTED, status_future.Get());

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  EXPECT_TRUE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));

  TestFuture<void> service_disconnect_future;
  service_remote().set_disconnect_handler(
      service_disconnect_future.GetCallback());
  TestFuture<void> geo_disconnect_future;
  geolocation.set_disconnect_handler(geo_disconnect_future.GetCallback());

  static_cast<RenderFrameHostImpl*>(rfh)->RenderFrameDeleted();

  EXPECT_EQ(GeolocationServiceImpl::GetForCurrentDocument(rfh), nullptr);
  EXPECT_TRUE(service_disconnect_future.Wait());
  EXPECT_TRUE(geo_disconnect_future.Wait());
  EXPECT_FALSE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));

  // Deleting again with no GeolocationServiceImpl attached must be a no-op.
  static_cast<RenderFrameHostImpl*>(rfh)->RenderFrameDeleted();
  EXPECT_EQ(GeolocationServiceImpl::GetForCurrentDocument(rfh), nullptr);
}

TEST_P(GeolocationServiceTest, DetachedGuestDeniedWhenPermissionGranted) {
  TestGuestDelegate guest_delegate(web_contents());
  const StoragePartitionConfig kGuestPartitionConfig =
      StoragePartitionConfig::Create(GetBrowserContext(), "test-embedder",
                                     "test-partition", /*in_memory=*/true);
  WebContents::CreateParams guest_params(
      GetBrowserContext(),
      SiteInstance::CreateForGuest(GetBrowserContext(), kGuestPartitionConfig));
  guest_params.guest_delegate = &guest_delegate;
  std::unique_ptr<WebContents> guest_web_contents =
      WebContents::Create(guest_params);
  RenderFrameHost* guest_rfh = guest_web_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(guest_rfh->GetSiteInstance()->GetSecurityPrincipal().IsGuest());
  ASSERT_EQ(main_rfh(), guest_rfh->GetParentOrOuterDocumentOrEmbedder());
  ASSERT_EQ(
      nullptr,
      static_cast<RenderFrameHostImpl*>(guest_rfh)
          ->GetParentOrOuterDocumentOrEmbedderExcludingProspectiveOwners());

  GrantGeolocationPermission();

  mojo::Remote<blink::mojom::GeolocationService> guest_service_remote;
  GeolocationServiceImpl::GetOrCreateForCurrentDocument(guest_rfh)->Bind(
      guest_service_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<Geolocation> geolocation;
  TestFuture<blink::mojom::PermissionStatus> create_geolocation_future;
  guest_service_remote->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), /*user_gesture=*/true,
      blink::mojom::GeolocationAccuracy::kPrecise,
      create_geolocation_future.GetCallback());

  TestFuture<void> disconnect_future;
  geolocation.set_disconnect_handler(disconnect_future.GetCallback());

  ASSERT_EQ(blink::mojom::PermissionStatus::DENIED,
            create_geolocation_future.Get());
  EXPECT_EQ(1, permission_manager()->request_count());
  EXPECT_EQ(nullptr, permission_manager()->last_subscription());
  EXPECT_TRUE(disconnect_future.Wait());
  EXPECT_FALSE(
      static_cast<WebContentsImpl*>(guest_web_contents.get())
          ->IsCapabilityActive(WebContentsCapabilityType::kGeolocation));
}

TEST_P(GeolocationServiceTest,
       NestedAttachedGuestSubscribesToOutermostEmbedder) {
  CreateEmbeddedFrameAndGeolocationService(
      /*allow_via_permissions_policy=*/true);
  ASSERT_NE(embedded_rfh()->GetLastCommittedOrigin(),
            main_rfh()->GetLastCommittedOrigin());

  TestWebContents* outer_guest = AttachGuestWebContents(
      static_cast<WebContentsImpl*>(web_contents()), embedded_rfh(),
      "outer-embedder", GURL("https://outer-guest.example/"));
  TestWebContents* inner_guest = AttachGuestWebContents(
      outer_guest, outer_guest->GetPrimaryMainFrame(), "inner-embedder",
      GURL("https://inner-guest.example/"));

  const GURL kInnerChildUrl("https://inner-child.example/child");
  network::ParsedPermissionsPolicy child_policy = {
      {network::mojom::PermissionsPolicyFeature::kGeolocation,
       std::vector{*network::OriginWithPossibleWildcards::FromOrigin(
           url::Origin::Create(kInnerChildUrl))},
       /*self_if_matches=*/std::nullopt,
       /*matches_all_origins=*/false,
       /*matches_opaque_src=*/false}};
  RenderFrameHost* guest_rfh =
      RenderFrameHostTester::For(inner_guest->GetPrimaryMainFrame())
          ->AppendChildWithPolicy("", child_policy);
  RenderFrameHostTester::For(guest_rfh)->InitializeRenderFrameIfNeeded();
  auto navigation_simulator =
      NavigationSimulator::CreateRendererInitiated(kInnerChildUrl, guest_rfh);
  navigation_simulator->Commit();
  guest_rfh = navigation_simulator->GetFinalRenderFrameHost();
  ASSERT_NE(guest_rfh, inner_guest->GetPrimaryMainFrame());
  ASSERT_TRUE(guest_rfh->GetSiteInstance()->GetSecurityPrincipal().IsGuest());

  GrantGeolocationPermission();

  mojo::Remote<blink::mojom::GeolocationService> guest_service_remote;
  GeolocationServiceImpl::GetOrCreateForCurrentDocument(guest_rfh)->Bind(
      guest_service_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<Geolocation> geolocation;
  TestFuture<blink::mojom::PermissionStatus> create_geolocation_future;
  guest_service_remote->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), /*user_gesture=*/true,
      blink::mojom::GeolocationAccuracy::kPrecise,
      create_geolocation_future.GetCallback());
  ASSERT_EQ(blink::mojom::PermissionStatus::GRANTED,
            create_geolocation_future.Get());

  PermissionResultSubscription* subscription =
      permission_manager()->last_subscription();
  ASSERT_TRUE(subscription);
  EXPECT_EQ(embedded_rfh()->GetGlobalId(),
            GlobalRenderFrameHostId(subscription->render_process_id,
                                    subscription->render_frame_id));
  EXPECT_EQ(GURL("https://www.google.com/"), subscription->requesting_origin);
  EXPECT_EQ(GURL("https://www.google.com/"), subscription->embedding_origin);

  TestFuture<GeopositionResultPtr> initial_position;
  geolocation->QueryNextPosition(initial_position.GetCallback());
  ASSERT_TRUE(initial_position.Get()->is_position());
  EXPECT_DOUBLE_EQ(kMockLatitude,
                   initial_position.Get()->get_position()->latitude);

  // Verify `GeolocationContext` is keyed to the guest main frame origin rather
  // than the child iframe's or embedder's origin.
  inner_guest->GetGeolocationContext()->OnPermissionUpdated(
      url::Origin::Create(kInnerChildUrl),
      device::mojom::GeolocationPermissionLevel::kDenied);
  inner_guest->GetGeolocationContext()->OnPermissionUpdated(
      main_rfh()->GetLastCommittedOrigin(),
      device::mojom::GeolocationPermissionLevel::kDenied);
  TestFuture<GeopositionResultPtr> flush_future;
  inner_guest->GetGeolocationContext()->QueryCachedPosition(
      flush_future.GetCallback());
  ASSERT_TRUE(flush_future.Wait());
  EXPECT_EQ(1u, geolocation_overrider()->GetGeolocationInstanceCount());

  // Wait for the next query to reach `FakeGeolocation` before revoking the
  // embedder subscription so `OnPermissionUpdated()` tears down an active
  // query.
  TestFuture<GeopositionResultPtr> revoked_position;
  geolocation->QueryNextPosition(revoked_position.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return geolocation_overrider()->GetQueryNextPositionCount() == 2u;
  }));
  TestFuture<void> disconnect_future;
  geolocation.set_disconnect_handler(disconnect_future.GetCallback());

  subscription->callback.Run(
      PermissionResult(PermissionStatus::DENIED,
                       PermissionStatusSource::UNSPECIFIED),
      /*ignore_status_override=*/false);

  ASSERT_TRUE(revoked_position.Get()->is_error());
  EXPECT_EQ(device::mojom::GeopositionErrorCode::kPermissionDenied,
            revoked_position.Get()->get_error()->error_code);
  EXPECT_TRUE(disconnect_future.Wait());
  EXPECT_FALSE(
      inner_guest->IsCapabilityActive(WebContentsCapabilityType::kGeolocation));
}

// Verifies that entering BackForwardCache detaches active GeolocationProxy
// instances from the Device Service and clears tab activity state immediately
// without racing a renderer disconnect, and that restoring from
// BackForwardCache closes any retained pre-BFCache pipe while allowing fresh
// connections.
TEST_P(GeolocationServiceTest,
       BackForwardCacheEntryDetachesActiveProxyAndStopsUpdates) {
  GrantGeolocationPermission();

  mojo::Remote<GeolocationService> main_service_remote;
  GeolocationServiceImpl::GetOrCreateForCurrentDocument(main_rfh())
      ->Bind(main_service_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<Geolocation> geolocation;
  TestFuture<PermissionStatus> status_future;
  main_service_remote->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), /*user_gesture=*/true,
      blink::mojom::GeolocationAccuracy::kPrecise, status_future.GetCallback());
  ASSERT_EQ(PermissionStatus::GRANTED, status_future.Get());
  ASSERT_NE(nullptr, permission_manager()->last_subscription());

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  EXPECT_TRUE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));

  TestFuture<GeopositionResultPtr> initial_position;
  geolocation->QueryNextPosition(initial_position.GetCallback());
  ASSERT_TRUE(initial_position.Get()->is_position());
  EXPECT_DOUBLE_EQ(kMockLatitude,
                   initial_position.Get()->get_position()->latitude);
  EXPECT_EQ(1u, geolocation_overrider()->GetGeolocationInstanceCount());

  // Queue an in-flight QueryNextPosition before entering BackForwardCache.
  geolocation_overrider()->Pause();
  geolocation->QueryNextPosition(base::BindOnce([](GeopositionResultPtr) {
    ADD_FAILURE() << "Position updated unexpectedly while in BFCache";
  }));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return geolocation_overrider()->GetQueryNextPositionCount() == 2u;
  }));

  TestFuture<void> disconnect_future;
  geolocation.set_disconnect_handler(disconnect_future.GetCallback());

  auto* main_rfh_impl = static_cast<RenderFrameHostImpl*>(main_rfh());
  main_rfh_impl->SetLifecycleState(
      RenderFrameHostImpl::LifecycleStateImpl::kInBackForwardCache);

  // Entering BFCache must immediately stop backend tracking and clear the
  // capability state without racing a disconnect against Blink's
  // PageVisibilityChanged().
  EXPECT_FALSE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));
  EXPECT_EQ(nullptr, permission_manager()->last_subscription());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return geolocation_overrider()->GetGeolocationInstanceCount() == 0u;
  }));
  EXPECT_FALSE(disconnect_future.IsReady());

  // Location updates while in BFCache must not reach the retained pipe.
  geolocation_overrider()->Resume();
  geolocation_overrider()->UpdateLocation(20.0, 30.0);
  geolocation->SetHighAccuracyHint(true);
  geolocation.FlushForTesting();
  EXPECT_FALSE(disconnect_future.IsReady());
  EXPECT_EQ(0u, geolocation_overrider()->GetGeolocationInstanceCount());

  // Restoring from BFCache closes any surviving pre-BFCache pipe.
  main_rfh_impl->SetLifecycleState(
      RenderFrameHostImpl::LifecycleStateImpl::kActive);
  EXPECT_TRUE(disconnect_future.Wait());
  EXPECT_FALSE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));

  // Creating a fresh Geolocation connection after restore works normally.
  mojo::Remote<Geolocation> fresh_geolocation;
  TestFuture<PermissionStatus> fresh_status_future;
  main_service_remote->CreateGeolocation(
      fresh_geolocation.BindNewPipeAndPassReceiver(), /*user_gesture=*/true,
      blink::mojom::GeolocationAccuracy::kPrecise,
      fresh_status_future.GetCallback());
  ASSERT_EQ(PermissionStatus::GRANTED, fresh_status_future.Get());
  EXPECT_NE(nullptr, permission_manager()->last_subscription());
  EXPECT_TRUE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));

  TestFuture<GeopositionResultPtr> restored_position;
  fresh_geolocation->QueryNextPosition(restored_position.GetCallback());
  ASSERT_TRUE(restored_position.Get()->is_position());
  EXPECT_DOUBLE_EQ(20.0, restored_position.Get()->get_position()->latitude);
  EXPECT_DOUBLE_EQ(30.0, restored_position.Get()->get_position()->longitude);
}

// Verifies that QueryNextPosition() calls sent on a detached pipe while in
// BackForwardCache receive no updates, and that an overlapped second
// QueryNextPosition() disconnects the pipe.
TEST_P(GeolocationServiceTest,
       BackForwardCacheQueryWhileDetachedIgnoredAndOverlappedDisconnects) {
  GrantGeolocationPermission();

  mojo::Remote<GeolocationService> main_service_remote;
  GeolocationServiceImpl::GetOrCreateForCurrentDocument(main_rfh())
      ->Bind(main_service_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<Geolocation> geolocation;
  TestFuture<PermissionStatus> status_future;
  main_service_remote->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), /*user_gesture=*/true,
      blink::mojom::GeolocationAccuracy::kPrecise, status_future.GetCallback());
  ASSERT_EQ(PermissionStatus::GRANTED, status_future.Get());

  TestFuture<GeopositionResultPtr> initial_position;
  geolocation->QueryNextPosition(initial_position.GetCallback());
  ASSERT_TRUE(initial_position.Get()->is_position());

  static_cast<RenderFrameHostImpl*>(main_rfh())
      ->SetLifecycleState(
          RenderFrameHostImpl::LifecycleStateImpl::kInBackForwardCache);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return geolocation_overrider()->GetGeolocationInstanceCount() == 0u;
  }));

  TestFuture<void> disconnect_future;
  geolocation.set_disconnect_handler(disconnect_future.GetCallback());

  // A single QueryNextPosition() while detached is held silently (avoiding a
  // disconnect race with honest Blink's PageVisibilityChanged()) and must not
  // receive updates.
  geolocation->QueryNextPosition(base::BindOnce([](GeopositionResultPtr) {
    ADD_FAILURE() << "Position updated unexpectedly while in BFCache";
  }));
  geolocation_overrider()->UpdateLocation(40.0, 50.0);
  geolocation.FlushForTesting();
  EXPECT_FALSE(disconnect_future.IsReady());
  EXPECT_EQ(0u, geolocation_overrider()->GetGeolocationInstanceCount());

  // An overlapped QueryNextPosition while detached still disconnects the pipe.
  geolocation->QueryNextPosition(base::BindOnce([](GeopositionResultPtr) {
    ADD_FAILURE() << "Position updated unexpectedly on overlapped query";
  }));
  EXPECT_TRUE(disconnect_future.Wait());
}

// Verifies that evicting a BFCached document closes any surviving detached
// Geolocation pipe.
TEST_P(GeolocationServiceTest, BackForwardCacheEvictionClosesDetachedProxy) {
  GrantGeolocationPermission();

  mojo::Remote<GeolocationService> main_service_remote;
  GeolocationServiceImpl::GetOrCreateForCurrentDocument(main_rfh())
      ->Bind(main_service_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<Geolocation> geolocation;
  TestFuture<PermissionStatus> status_future;
  main_service_remote->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), /*user_gesture=*/true,
      blink::mojom::GeolocationAccuracy::kPrecise, status_future.GetCallback());
  ASSERT_EQ(PermissionStatus::GRANTED, status_future.Get());

  TestFuture<void> disconnect_future;
  geolocation.set_disconnect_handler(disconnect_future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return geolocation_overrider()->GetGeolocationInstanceCount() == 1u;
  }));

  auto* main_rfh_impl = static_cast<RenderFrameHostImpl*>(main_rfh());
  main_rfh_impl->SetLifecycleState(
      RenderFrameHostImpl::LifecycleStateImpl::kInBackForwardCache);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return geolocation_overrider()->GetGeolocationInstanceCount() == 0u;
  }));

  main_rfh_impl->SetLifecycleState(
      RenderFrameHostImpl::LifecycleStateImpl::kReadyToBeDeleted);
  EXPECT_TRUE(disconnect_future.Wait());
}

// Verifies that transitioning a document to pending deletion (unload handlers)
// immediately detaches active proxies, clears tab activity, and blocks updates.
TEST_P(GeolocationServiceTest, PendingDeletionDetachesActiveProxy) {
  GrantGeolocationPermission();

  mojo::Remote<GeolocationService> main_service_remote;
  GeolocationServiceImpl::GetOrCreateForCurrentDocument(main_rfh())
      ->Bind(main_service_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<Geolocation> geolocation;
  TestFuture<PermissionStatus> status_future;
  main_service_remote->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), /*user_gesture=*/true,
      blink::mojom::GeolocationAccuracy::kPrecise, status_future.GetCallback());
  ASSERT_EQ(PermissionStatus::GRANTED, status_future.Get());

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  EXPECT_TRUE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return geolocation_overrider()->GetGeolocationInstanceCount() == 1u;
  }));

  static_cast<RenderFrameHostImpl*>(main_rfh())
      ->SetLifecycleState(
          RenderFrameHostImpl::LifecycleStateImpl::kRunningUnloadHandlers);

  EXPECT_FALSE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return geolocation_overrider()->GetGeolocationInstanceCount() == 0u;
  }));

  geolocation->QueryNextPosition(base::BindOnce([](GeopositionResultPtr) {
    ADD_FAILURE() << "Position updated unexpectedly while pending deletion";
  }));
  geolocation_overrider()->UpdateLocation(25.0, 35.0);
  geolocation.FlushForTesting();
}

// Verifies that a subframe entering BackForwardCache detaches its active proxy
// and that a subsequent renderer disconnect cleans up without double-decrement.
TEST_P(GeolocationServiceTest,
       SubframeEnteringBackForwardCacheDetachesActiveProxy) {
  CreateEmbeddedFrameAndGeolocationService(
      /*allow_via_permissions_policy=*/true);
  GrantGeolocationPermission();

  mojo::Remote<Geolocation> geolocation;
  TestFuture<PermissionStatus> status_future;
  service_remote()->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), /*user_gesture=*/true,
      blink::mojom::GeolocationAccuracy::kPrecise, status_future.GetCallback());
  ASSERT_EQ(PermissionStatus::GRANTED, status_future.Get());

  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents());
  EXPECT_TRUE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return geolocation_overrider()->GetGeolocationInstanceCount() == 1u;
  }));

  static_cast<RenderFrameHostImpl*>(embedded_rfh())
      ->SetLifecycleState(
          RenderFrameHostImpl::LifecycleStateImpl::kInBackForwardCache);

  EXPECT_FALSE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return geolocation_overrider()->GetGeolocationInstanceCount() == 0u;
  }));

  auto* service = GeolocationServiceImpl::GetForCurrentDocument(embedded_rfh());
  ASSERT_TRUE(service);
  EXPECT_EQ(1u, service->GetDetachedProxyCountForTesting());

  // Client disconnecting a detached proxy (as honest Blink does on
  // PageVisibilityChanged) must clean up without double-decrementing activity.
  geolocation.reset();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return service->GetDetachedProxyCountForTesting() == 0u; }));
  EXPECT_FALSE(web_contents_impl->IsCapabilityActive(
      WebContentsCapabilityType::kGeolocation));
}

// Verifies that an in-flight CreateGeolocation() permission request resolving
// as granted after the frame becomes inactive is denied without binding a proxy
// or incrementing tab activity.
TEST_P(GeolocationServiceTest,
       InFlightPermissionRequestDeniedWhenFrameBecomesInactive) {
  mojo::Remote<GeolocationService> main_service_remote;
  GeolocationServiceImpl::GetOrCreateForCurrentDocument(main_rfh())
      ->Bind(main_service_remote.BindNewPipeAndPassReceiver());

  TestFuture<PermissionCallback> pending_permission_future;
  permission_manager()->SetRequestCallback(
      pending_permission_future.GetRepeatingCallback());

  mojo::Remote<Geolocation> geolocation;
  TestFuture<PermissionStatus> status_future;
  main_service_remote->CreateGeolocation(
      geolocation.BindNewPipeAndPassReceiver(), /*user_gesture=*/true,
      blink::mojom::GeolocationAccuracy::kPrecise, status_future.GetCallback());
  TestFuture<void> disconnect_future;
  geolocation.set_disconnect_handler(disconnect_future.GetCallback());

  PermissionCallback pending_callback = pending_permission_future.Take();

  static_cast<RenderFrameHostImpl*>(main_rfh())
      ->SetLifecycleState(
          RenderFrameHostImpl::LifecycleStateImpl::kInBackForwardCache);

  std::move(pending_callback).Run({MakePreciseGrantedPermissionResult()});

  EXPECT_EQ(PermissionStatus::DENIED, status_future.Get());
  EXPECT_TRUE(disconnect_future.Wait());
  EXPECT_EQ(0u, geolocation_overrider()->GetGeolocationInstanceCount());
  EXPECT_FALSE(
      static_cast<WebContentsImpl*>(web_contents())
          ->IsCapabilityActive(WebContentsCapabilityType::kGeolocation));
}

}  // namespace
}  // namespace content
