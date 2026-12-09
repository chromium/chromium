// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/geolocation/geolocation_service_impl.h"

#include <memory>
#include <optional>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_utils.h"
#include "components/content_settings/core/common/features.h"
#include "content/browser/permissions/permission_controller_impl.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/common/features.h"
#include "content/public/browser/device_service.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_request_description.h"
#include "content/public/browser/permission_result.h"
#include "content/public/common/content_features.h"
#include "content/public/test/mock_permission_manager.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/test/test_render_frame_host.h"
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
    request_callback_.Run(std::move(callback));
  }

  void SetRequestCallback(
      base::RepeatingCallback<void(PermissionCallback)> request_callback) {
    request_callback_ = std::move(request_callback);
  }

  void SetExpectedPermissionType(blink::PermissionType type) {
    expected_permission_type_ = type;
  }

 private:
  base::RepeatingCallback<void(PermissionCallback)> request_callback_;
  blink::PermissionType expected_permission_type_ =
      blink::PermissionType::GEOLOCATION;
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
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGeolocationProxy);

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
    feature_list.InitWithFeatures(
        /*enabled_features=*/{features::kGeolocationProxy},
        /*disabled_features=*/{features::kOriginKeyedProcessesByDefault});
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

}  // namespace
}  // namespace content
