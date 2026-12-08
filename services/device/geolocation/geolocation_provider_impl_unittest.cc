// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/device/geolocation/geolocation_provider_impl.h"

#include <memory>
#include <string>

#include "base/at_exit.h"
#include "base/barrier_closure.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
#include "base/threading/thread_checker.h"
#include "base/time/time.h"
#include "components/content_settings/core/common/features.h"
#include "services/device/geolocation/fake_location_provider.h"
#include "services/device/public/cpp/device_features.h"
#include "services/device/public/cpp/geolocation/location_system_permission_status.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
#include "services/device/public/cpp/test/fake_geolocation_system_permission_manager.h"
#endif

namespace device {
namespace {

using ::base::test::TestFuture;
using ::device::LocationSystemPermissionStatus;

}  // namespace

class GeolocationProviderTest : public testing::Test {
 public:
  void SetUp() override {
#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
    if (features::IsOsLevelGeolocationPermissionSupportEnabled()) {
      fake_geolocation_system_permission_manager_ =
          std::make_unique<FakeGeolocationSystemPermissionManager>();
      GeolocationProviderImpl::SetGeolocationSystemPermissionManagerForTesting(
          static_cast<GeolocationSystemPermissionManager*>(
              fake_geolocation_system_permission_manager_.get()));
    }
#endif
  }

 protected:
  GeolocationProviderTest()
      : task_environment_(
            base::test::SingleThreadTaskEnvironment::MainThreadType::UI,
            base::test::SingleThreadTaskEnvironment::TimeSource::MOCK_TIME) {
    mojom::Geoposition& position1 = *position_result1_->get_position();
    position1.latitude = 12;
    position1.longitude = 34;
    position1.accuracy = 56;
    position1.timestamp = base::Time::Now();

    mojom::Geoposition& position2 = *position_result2_->get_position();
    position2.latitude = 13;
    position2.longitude = 34;
    position2.accuracy = 56;
    position2.timestamp = base::Time::Now();
  }

  GeolocationProviderTest(const GeolocationProviderTest&) = delete;
  GeolocationProviderTest& operator=(const GeolocationProviderTest&) = delete;

  ~GeolocationProviderTest() override = default;

  void TearDown() override {
    if (auto* p = GeolocationProviderImpl::GetInstanceIfExistsForTesting()) {
      p->OverrideLocationForTesting(nullptr);
    }
  }

  GeolocationProviderImpl* provider() {
    return GeolocationProviderImpl::GetInstance();
  }

  FakeLocationProvider* location_provider_manager() {
    return location_provider_manager_;
  }

  void SetSystemPermission(LocationSystemPermissionStatus status) {
#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
    fake_geolocation_system_permission_manager_->SetSystemPermission(status);
    RunUntilIdle();
#endif
  }
  void RunUntilIdle() { task_environment_.RunUntilIdle(); }

  // Called on test thread.
  void SetFakeLocationProviderManager();
  bool ProvidersStarted();
  void SendMockLocation(const mojom::GeopositionResult& result);

  bool GetIsRunningPrecise() {
    return provider()->is_running_precise_for_testing();
  }

  device::mojom::GeopositionResultPtr position_result1_ =
      mojom::GeopositionResult::NewPosition(mojom::Geoposition::New());

  device::mojom::GeopositionResultPtr position_result2_ =
      mojom::GeopositionResult::NewPosition(mojom::Geoposition::New());

  device::mojom::GeopositionResultPtr error_result_ =
      mojom::GeopositionResult::NewError(mojom::GeopositionError::New(
          mojom::GeopositionErrorCode::kPermissionDenied,
          GeolocationProviderImpl::kSystemPermissionDeniedErrorMessage,
          GeolocationProviderImpl::kSystemPermissionDeniedErrorTechnical));

  base::test::SingleThreadTaskEnvironment task_environment_;

 private:
  // Called on provider thread.
  bool GetProvidersStarted();

#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
  std::unique_ptr<FakeGeolocationSystemPermissionManager>
      fake_geolocation_system_permission_manager_;
#endif
  // |at_exit| must be initialized before all other variables so that it is
  // available to register with Singletons and can handle tear down when the
  // test completes.
  base::ShadowingAtExitManager at_exit_;

  base::ThreadChecker thread_checker_;

  // Owned by the GeolocationProviderImpl class.
  raw_ptr<FakeLocationProvider> location_provider_manager_ = nullptr;

  // True if |location_provider_manager_| is started.
  bool is_started_;
};

class GeolocationProviderApproxGeoTest : public GeolocationProviderTest {
 protected:
  GeolocationProviderApproxGeoTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{content_settings::features::
                                  kApproximateGeolocationPermission},
        /*disabled_features=*/{});

    // Create a precise position result.
    precise_position_result_ =
        mojom::GeopositionResult::NewPosition(mojom::Geoposition::New());
    precise_position_result_->get_position()->latitude = 1.0;
    precise_position_result_->get_position()->longitude = 2.0;
    precise_position_result_->get_position()->accuracy = 10.0;
    precise_position_result_->get_position()->is_precise = true;
    precise_position_result_->get_position()->timestamp = base::Time::Now();

#if BUILDFLAG(IS_ANDROID)
    // Create an approximate position result.
    approximate_position_result_ =
        mojom::GeopositionResult::NewPosition(mojom::Geoposition::New());
    approximate_position_result_->get_position()->latitude = 3.0;
    approximate_position_result_->get_position()->longitude = 4.0;
    approximate_position_result_->get_position()->accuracy = 100.0;
    approximate_position_result_->get_position()->is_precise = false;
    approximate_position_result_->get_position()->timestamp = base::Time::Now();
#endif
  }

  device::mojom::GeopositionResultPtr precise_position_result_;
#if BUILDFLAG(IS_ANDROID)
  device::mojom::GeopositionResultPtr approximate_position_result_;
#endif

 private:
  base::test::ScopedFeatureList feature_list_;
};

void GeolocationProviderTest::SetFakeLocationProviderManager() {
  ASSERT_FALSE(location_provider_manager_);
  auto location_provider_manager = std::make_unique<FakeLocationProvider>();
  location_provider_manager_ = location_provider_manager.get();
  provider()->SetLocationProviderManagerForTesting(
      std::move(location_provider_manager));
}

bool GeolocationProviderTest::ProvidersStarted() {
  DCHECK(provider()->IsRunning());
  DCHECK(thread_checker_.CalledOnValidThread());

  TestFuture<bool> future;
  provider()->task_runner()->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&GeolocationProviderTest::GetProvidersStarted,
                     base::Unretained(this)),
      future.GetCallback());
  return future.Get();
}

bool GeolocationProviderTest::GetProvidersStarted() {
  DCHECK(provider()->task_runner()->BelongsToCurrentThread());
  is_started_ = location_provider_manager()->state() !=
                mojom::GeolocationDiagnostics::ProviderState::kStopped;
  return is_started_;
}

void GeolocationProviderTest::SendMockLocation(
    const mojom::GeopositionResult& result) {
  DCHECK(provider()->IsRunning());
  DCHECK(thread_checker_.CalledOnValidThread());
  provider()->task_runner()->PostTask(
      FROM_HERE, base::BindOnce(&GeolocationProviderImpl::OnLocationUpdate,
                                base::Unretained(provider()),
                                location_provider_manager_, result.Clone()));
}

// Regression test for http://crbug.com/59377
TEST_F(GeolocationProviderTest, OnPermissionGrantedWithoutObservers) {
  EXPECT_FALSE(provider()->user_did_opt_into_location_services_for_testing());
  provider()->UserDidOptIntoLocationServices();
  EXPECT_TRUE(provider()->user_did_opt_into_location_services_for_testing());
  provider()->clear_user_did_opt_into_location_services_for_testing();
}

TEST_F(GeolocationProviderTest, StartStop) {
  SetFakeLocationProviderManager();
  EXPECT_FALSE(provider()->IsRunning());
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);
  base::CallbackListSubscription subscription =
      provider()->AddLocationUpdateCallback(base::DoNothing(),
                                            /*enable_high_accuracy=*/false);
  EXPECT_TRUE(provider()->IsRunning());
  EXPECT_TRUE(ProvidersStarted());

  subscription = {};

  EXPECT_FALSE(ProvidersStarted());
  EXPECT_TRUE(provider()->IsRunning());
}

class GeolocationProviderTestWithApproxLocation
    : public base::test::WithFeatureOverride,
      public GeolocationProviderTest {
 public:
  GeolocationProviderTestWithApproxLocation()
      : base::test::WithFeatureOverride(
            content_settings::features::kApproximateGeolocationPermission) {}
};

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(
    GeolocationProviderTestWithApproxLocation);

TEST_P(GeolocationProviderTestWithApproxLocation, StalePositionNotSent) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  {
    TestFuture<mojom::GeopositionResultPtr> future1;

    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        mock_callback1;
    EXPECT_CALL(mock_callback1, Run)
        .WillOnce([&](const mojom::GeopositionResult& result) {
          future1.SetValue(result.Clone());
        });

    base::CallbackListSubscription subscription =
        provider()->AddLocationUpdateCallback(mock_callback1.Get(),
                                              /*enable_high_accuracy=*/true);
    SendMockLocation(*position_result1_);
    EXPECT_EQ(future1.Get()->get_position(), position_result1_->get_position());
    subscription = {};
  }

  {
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        mock_callback2;

    // After adding a second callback, check that no unexpected position update
    // is sent.
    EXPECT_CALL(mock_callback2, Run).Times(0);
    base::CallbackListSubscription subscription2 =
        provider()->AddLocationUpdateCallback(mock_callback2.Get(),
                                              /*enable_high_accuracy=*/true);
    base::RunLoop().RunUntilIdle();

    // The second callback should receive the new position now.
    TestFuture<mojom::GeopositionResultPtr> future2;
    EXPECT_CALL(mock_callback2, Run)
        .WillOnce([&](const mojom::GeopositionResult& result) {
          future2.SetValue(result.Clone());
        });
    SendMockLocation(*position_result2_);
    EXPECT_EQ(future2.Get()->get_position(), position_result2_->get_position());
    subscription2 = {};
  }

  EXPECT_FALSE(ProvidersStarted());
}

TEST_F(GeolocationProviderTest, OverrideLocationForTesting) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  provider()->OverrideLocationForTesting(error_result_->Clone());
  // Adding a callback when the location is overridden should synchronously
  // invoke the callback with our overridden position.
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      mock_callback;
  EXPECT_CALL(mock_callback, Run);
  base::CallbackListSubscription subscription =
      provider()->AddLocationUpdateCallback(mock_callback.Get(), false);
  subscription = {};
  // Wait for the providers to be stopped now that all clients are gone.
  EXPECT_FALSE(ProvidersStarted());
}

TEST_F(GeolocationProviderTest, ClearOverrideLocationForTesting) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  // Set an override.
  provider()->OverrideLocationForTesting(error_result_->Clone());

  // Clear the override.
  provider()->OverrideLocationForTesting(nullptr);

  // The cached position should be cleared.
  EXPECT_FALSE(provider()->GetCachedPosition());

  // Adding a callback should not synchronously invoke it with the cleared
  // override.
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      mock_callback;
  EXPECT_CALL(mock_callback, Run).Times(0);
  base::CallbackListSubscription subscription =
      provider()->AddLocationUpdateCallback(mock_callback.Get(), false);

  // Wait for the providers to be stopped now that all clients are gone.
  subscription = {};
  EXPECT_FALSE(ProvidersStarted());
}

// Verifies that when the `kApproximateGeolocationPermission` feature is
// disabled, GeolocationProviderImpl operates in legacy mode and does not
// coarsen location updates: a precise position fix (geographic coordinate
// estimate with high accuracy, e.g. 15m) reported by the underlying location
// provider is passed through unchanged to all registered clients, even if they
// requested low accuracy (enable_high_accuracy = false).
TEST_F(GeolocationProviderTest, FeatureDisabledPreservesPreciseFix) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      content_settings::features::kApproximateGeolocationPermission);

  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  TestFuture<mojom::GeopositionResultPtr> low_accuracy_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_accuracy_callback;
  EXPECT_CALL(low_accuracy_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        low_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription low_accuracy_subscription =
      provider()->AddLocationUpdateCallback(low_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/false);

  auto precise_result =
      mojom::GeopositionResult::NewPosition(mojom::Geoposition::New());
  precise_result->get_position()->latitude = 37.4219999;
  precise_result->get_position()->longitude = -122.0840575;
  precise_result->get_position()->accuracy = 15.0;
  precise_result->get_position()->is_precise = true;
  precise_result->get_position()->timestamp = base::Time::Now();

  SendMockLocation(*precise_result);
  auto result = low_accuracy_future.Take();
  EXPECT_TRUE(result->is_position());
  EXPECT_TRUE(result->get_position()->is_precise);
  EXPECT_DOUBLE_EQ(result->get_position()->latitude, 37.4219999);
  EXPECT_DOUBLE_EQ(result->get_position()->longitude, -122.0840575);
  EXPECT_DOUBLE_EQ(result->get_position()->accuracy, 15.0);
}

namespace {

class MockGeolocationInternalsObserver
    : public mojom::GeolocationInternalsObserver {
 public:
  MOCK_METHOD(void,
              OnDiagnosticsChanged,
              (mojom::GeolocationDiagnosticsPtr),
              (override));
  void OnNetworkLocationRequested(
      std::vector<mojom::AccessPointDataPtr> request) override {}
  void OnNetworkLocationReceived(
      mojom::NetworkLocationResponsePtr response) override {}

  void Bind(
      mojo::PendingReceiver<mojom::GeolocationInternalsObserver> receiver) {
    receiver_.Bind(std::move(receiver));
  }
  void Disconnect() { receiver_.reset(); }

 private:
  mojo::Receiver<mojom::GeolocationInternalsObserver> receiver_{this};
};

}  // namespace

TEST_F(GeolocationProviderTest, InitializeWhileObservingDiagnostics) {
  // Add the observer and wait for the initial update.
  MockGeolocationInternalsObserver observer;
  mojo::PendingRemote<mojom::GeolocationInternalsObserver> remote;
  observer.Bind(remote.InitWithNewPipeAndPassReceiver());
  TestFuture<mojom::GeolocationDiagnosticsPtr> add_observer_future;
  provider()->AddInternalsObserver(std::move(remote),
                                   add_observer_future.GetCallback());
  // AddInternalsObserver invokes the callback with nullptr if the API
  // implementation is not yet initialized.
  EXPECT_FALSE(add_observer_future.Get());
  EXPECT_FALSE(provider()->IsRunning());

  // Add a subscription so the provider will be initialized and started.
  TestFuture<mojom::GeolocationDiagnosticsPtr> provider_started_future;
  EXPECT_CALL(observer, OnDiagnosticsChanged).WillOnce([&](auto diagnostics) {
    provider_started_future.SetValue(std::move(diagnostics));
  });
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);
  base::CallbackListSubscription subscription =
      provider()->AddLocationUpdateCallback(base::DoNothing(),
                                            /*enable_high_accuracy=*/false);
  EXPECT_TRUE(ProvidersStarted());

  // Starting the provider updates diagnostics.
  ASSERT_TRUE(provider_started_future.Get());
  EXPECT_EQ(provider_started_future.Get()->provider_state,
            mojom::GeolocationDiagnostics::ProviderState::kLowAccuracy);

  // Calling OnInternalsUpdated updates diagnostics.
  TestFuture<mojom::GeolocationDiagnosticsPtr> internals_updated_future;
  EXPECT_CALL(observer, OnDiagnosticsChanged).WillOnce([&](auto diagnostics) {
    internals_updated_future.SetValue(std::move(diagnostics));
  });
  provider()->SimulateInternalsUpdatedForTesting();
  ASSERT_TRUE(internals_updated_future.Get());
  EXPECT_EQ(internals_updated_future.Get()->provider_state,
            mojom::GeolocationDiagnostics::ProviderState::kLowAccuracy);

  // Stopping the provider updates diagnostics.
  TestFuture<mojom::GeolocationDiagnosticsPtr> provider_stopped_future;
  EXPECT_CALL(observer, OnDiagnosticsChanged).WillOnce([&](auto diagnostics) {
    provider_stopped_future.SetValue(std::move(diagnostics));
  });
  subscription = {};
  EXPECT_FALSE(ProvidersStarted());
  ASSERT_TRUE(provider_stopped_future.Get());
  EXPECT_EQ(provider_stopped_future.Get()->provider_state,
            mojom::GeolocationDiagnostics::ProviderState::kStopped);
}

TEST_F(GeolocationProviderTest, MultipleDiagnosticsObservers) {
  // Add a subscription so the provider will be started.
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);
  base::CallbackListSubscription subscription =
      provider()->AddLocationUpdateCallback(base::DoNothing(),
                                            /*enable_high_accuracy=*/true);
  EXPECT_TRUE(ProvidersStarted());

  // Add two internals observers. Both receive diagnostics indicating the
  // provider is started.
  MockGeolocationInternalsObserver observer1;
  {
    mojo::PendingRemote<mojom::GeolocationInternalsObserver> remote;
    observer1.Bind(remote.InitWithNewPipeAndPassReceiver());
    TestFuture<mojom::GeolocationDiagnosticsPtr> future;
    provider()->AddInternalsObserver(std::move(remote), future.GetCallback());
    ASSERT_TRUE(future.Get());
    EXPECT_EQ(future.Get()->provider_state,
              mojom::GeolocationDiagnostics::ProviderState::kHighAccuracy);
  }
  MockGeolocationInternalsObserver observer2;
  {
    mojo::PendingRemote<mojom::GeolocationInternalsObserver> remote;
    observer2.Bind(remote.InitWithNewPipeAndPassReceiver());
    TestFuture<mojom::GeolocationDiagnosticsPtr> future;
    provider()->AddInternalsObserver(std::move(remote), future.GetCallback());
    ASSERT_TRUE(future.Get());
    EXPECT_EQ(future.Get()->provider_state,
              mojom::GeolocationDiagnostics::ProviderState::kHighAccuracy);
  }

  // Call OnInternalsUpdated. Both observers are notified.
  {
    base::RunLoop loop;
    auto barrier_closure = base::BarrierClosure(2, loop.QuitClosure());
    mojom::GeolocationDiagnosticsPtr diagnostics1;
    EXPECT_CALL(observer1, OnDiagnosticsChanged)
        .WillOnce([&](auto diagnostics) {
          diagnostics1 = std::move(diagnostics);
          barrier_closure.Run();
        });
    mojom::GeolocationDiagnosticsPtr diagnostics2;
    EXPECT_CALL(observer2, OnDiagnosticsChanged)
        .WillOnce([&](auto diagnostics) {
          diagnostics2 = std::move(diagnostics);
          barrier_closure.Run();
        });
    provider()->SimulateInternalsUpdatedForTesting();
    loop.Run();
    ASSERT_TRUE(diagnostics1);
    EXPECT_EQ(diagnostics1->provider_state,
              mojom::GeolocationDiagnostics::ProviderState::kHighAccuracy);
    ASSERT_TRUE(diagnostics2);
    EXPECT_EQ(diagnostics2->provider_state,
              mojom::GeolocationDiagnostics::ProviderState::kHighAccuracy);
  }

  // Disconnect observer1.
  observer1.Disconnect();

  // Call OnInternalsUpdated. Only observer2 is notified.
  {
    TestFuture<mojom::GeolocationDiagnosticsPtr> future;
    EXPECT_CALL(observer2, OnDiagnosticsChanged)
        .WillOnce(
            [&](auto diagnostics) { future.SetValue(std::move(diagnostics)); });
    provider()->SimulateInternalsUpdatedForTesting();
    ASSERT_TRUE(future.Get());
    EXPECT_EQ(future.Get()->provider_state,
              mojom::GeolocationDiagnostics::ProviderState::kHighAccuracy);
  }
}

TEST_F(GeolocationProviderApproxGeoTest, PreciseOnlyMode) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  TestFuture<mojom::GeopositionResultPtr> high_accuracy_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_accuracy_callback;
  EXPECT_CALL(high_accuracy_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        high_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription high_accuracy_subscription =
      provider()->AddLocationUpdateCallback(high_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/true);

  EXPECT_TRUE(GetIsRunningPrecise());

  SendMockLocation(*precise_position_result_);
  EXPECT_TRUE(high_accuracy_future.Get()->is_position());
  EXPECT_EQ(high_accuracy_future.Get()->get_position(),
            precise_position_result_->get_position());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(GeolocationProviderApproxGeoTest, ApproximateOnlyMode) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  TestFuture<mojom::GeopositionResultPtr> low_accuracy_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_accuracy_callback;
  EXPECT_CALL(low_accuracy_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        low_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription low_accuracy_subscription =
      provider()->AddLocationUpdateCallback(low_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/false);

  EXPECT_FALSE(GetIsRunningPrecise());

  SendMockLocation(*approximate_position_result_);
  EXPECT_TRUE(low_accuracy_future.Get()->is_position());
  EXPECT_EQ(low_accuracy_future.Get()->get_position(),
            approximate_position_result_->get_position());
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(GeolocationProviderApproxGeoTest, ErrorBroadcast) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  TestFuture<mojom::GeopositionResultPtr> high_accuracy_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_accuracy_callback;
  EXPECT_CALL(high_accuracy_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        high_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription high_accuracy_subscription =
      provider()->AddLocationUpdateCallback(high_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/true);

  TestFuture<mojom::GeopositionResultPtr> low_accuracy_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_accuracy_callback;
  EXPECT_CALL(low_accuracy_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        low_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription low_accuracy_subscription =
      provider()->AddLocationUpdateCallback(low_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/false);

#if BUILDFLAG(IS_ANDROID)
  // When there are both high and low accuracy callbacks, Android uses
  // approximate accuracy.
  EXPECT_FALSE(GetIsRunningPrecise());
#else
  // On Desktop with `kApproximateGeolocationPermission` enabled, the provider
  // always runs in precise mode when any client is active.
  EXPECT_TRUE(GetIsRunningPrecise());
#endif

  SendMockLocation(*error_result_);
  EXPECT_EQ(high_accuracy_future.Get()->get_error(),
            error_result_->get_error());
  EXPECT_EQ(low_accuracy_future.Get()->get_error(), error_result_->get_error());
}

TEST_F(GeolocationProviderApproxGeoTest, ConcurrentMode) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  // Add a high accuracy client.
  TestFuture<mojom::GeopositionResultPtr> high_accuracy_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_accuracy_callback;
  EXPECT_CALL(high_accuracy_callback, Run)
      .WillRepeatedly([&](const mojom::GeopositionResult& result) {
        high_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription high_accuracy_subscription =
      provider()->AddLocationUpdateCallback(high_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/true);
  EXPECT_TRUE(GetIsRunningPrecise());

  // Add a low accuracy client.
  TestFuture<mojom::GeopositionResultPtr> low_accuracy_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_accuracy_callback;
  EXPECT_CALL(low_accuracy_callback, Run)
      .WillRepeatedly([&](const mojom::GeopositionResult& result) {
        low_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription low_accuracy_subscription =
      provider()->AddLocationUpdateCallback(low_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/false);

#if BUILDFLAG(IS_ANDROID)
  // Ensure that we are running approximate accuracy in concurrent mode on
  // Android.
  EXPECT_FALSE(GetIsRunningPrecise());

  // Send an approximate location update. Both low-accuracy and high-accuracy
  // clients should receive it.
  SendMockLocation(*approximate_position_result_);
  EXPECT_EQ(low_accuracy_future.Get()->get_position()->latitude,
            approximate_position_result_->get_position()->latitude);
  EXPECT_EQ(high_accuracy_future.Get()->get_position()->latitude,
            approximate_position_result_->get_position()->latitude);
#else
  // On Desktop with `kApproximateGeolocationPermission` enabled, the provider
  // always runs in precise mode when any client is active.
  EXPECT_TRUE(GetIsRunningPrecise());

  // Send a precise location update. High accuracy client receives the precise
  // fix, while low accuracy client receives a coarsened fix.
  SendMockLocation(*precise_position_result_);
  auto high_result = high_accuracy_future.Take();
  EXPECT_TRUE(high_result->is_position());
  EXPECT_TRUE(high_result->get_position()->is_precise);
  EXPECT_EQ(high_result->get_position()->latitude,
            precise_position_result_->get_position()->latitude);
  EXPECT_EQ(high_result->get_position()->longitude,
            precise_position_result_->get_position()->longitude);
  EXPECT_EQ(high_result->get_position()->accuracy,
            precise_position_result_->get_position()->accuracy);

  auto low_result = low_accuracy_future.Take();
  EXPECT_TRUE(low_result->is_position());
  EXPECT_FALSE(low_result->get_position()->is_precise);
  EXPECT_NE(low_result->get_position()->latitude,
            precise_position_result_->get_position()->latitude);
  EXPECT_GE(low_result->get_position()->accuracy, 2000.0);
#endif
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(GeolocationProviderApproxGeoTest,
       ApproximateOnlyModeCoarsensPreciseFix) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  TestFuture<mojom::GeopositionResultPtr> low_accuracy_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_accuracy_callback;
  EXPECT_CALL(low_accuracy_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        low_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription low_accuracy_subscription =
      provider()->AddLocationUpdateCallback(low_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/false);

  EXPECT_TRUE(GetIsRunningPrecise());

  // When the provider returns a precise position, the low accuracy client
  // receives a coarsened position.
  SendMockLocation(*precise_position_result_);
  auto result = low_accuracy_future.Take();
  EXPECT_TRUE(result->is_position());
  EXPECT_FALSE(result->get_position()->is_precise);
  EXPECT_NE(result->get_position()->latitude,
            precise_position_result_->get_position()->latitude);
  EXPECT_GE(result->get_position()->accuracy, 2000.0);
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
TEST_F(GeolocationProviderApproxGeoTest,
       AddHighAccuracyCallbackWithLowAccuracyCache) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  // 1. Send an approximate location update to populate the cache.
  TestFuture<mojom::GeopositionResultPtr> low_accuracy_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_accuracy_callback;
  EXPECT_CALL(low_accuracy_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        low_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription low_accuracy_subscription =
      provider()->AddLocationUpdateCallback(low_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/false);
  SendMockLocation(*approximate_position_result_);
  EXPECT_TRUE(low_accuracy_future.Wait());

  // 2. Add a high accuracy callback while the low accuracy subscription is
  // still active. On Android, concurrent mode runs in approximate mode, so the
  // high accuracy callback immediately receives the cached approximate result.
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_accuracy_callback;
  TestFuture<mojom::GeopositionResultPtr> high_accuracy_future;
  EXPECT_CALL(high_accuracy_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        high_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription high_accuracy_subscription =
      provider()->AddLocationUpdateCallback(high_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/true);
  EXPECT_FALSE(GetIsRunningPrecise());
  EXPECT_EQ(high_accuracy_future.Get()->get_position()->latitude,
            approximate_position_result_->get_position()->latitude);
}

TEST_F(GeolocationProviderApproxGeoTest,
       HighAccuracyCacheClearedWhenHighAccuracyClientsDisconnect) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  // 1. High-accuracy client receives a precise fix.
  TestFuture<mojom::GeopositionResultPtr> high_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_callback;
  EXPECT_CALL(high_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        high_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription high_sub =
      provider()->AddLocationUpdateCallback(high_callback.Get(),
                                            /*enable_high_accuracy=*/true);
  SendMockLocation(*precise_position_result_);
  ASSERT_TRUE(high_future.Take()->is_position());

  // 2. Keep a low-accuracy client subscribed while the high-accuracy client
  // disconnects so `high_accuracy_result_` is cleared while `low_sub` stays
  // active.
  base::CallbackListSubscription low_sub =
      provider()->AddLocationUpdateCallback(base::DoNothing(),
                                            /*enable_high_accuracy=*/false);
  high_sub = {};

  EXPECT_FALSE(provider()->GetCachedPosition());

  // 3. A subsequent high-accuracy client must not receive the stale precise
  // fix synchronously.
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_callback2;
  EXPECT_CALL(high_callback2, Run).Times(0);
  base::CallbackListSubscription high_sub2 =
      provider()->AddLocationUpdateCallback(high_callback2.Get(),
                                            /*enable_high_accuracy=*/true);
  EXPECT_TRUE(ProvidersStarted());
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(GeolocationProviderApproxGeoTest,
       OverrideLocationForTestingBeforeSubscribe) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  // Override with a precise position while no clients are subscribed
  // (`is_running_precise_` is false).
  provider()->OverrideLocationForTesting(precise_position_result_->Clone());

  {
    TestFuture<mojom::GeopositionResultPtr> high_future;
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        high_callback;
    EXPECT_CALL(high_callback, Run)
        .WillOnce([&](const mojom::GeopositionResult& result) {
          high_future.SetValue(result.Clone());
        });
    base::CallbackListSubscription high_sub =
        provider()->AddLocationUpdateCallback(high_callback.Get(),
                                              /*enable_high_accuracy=*/true);
    ASSERT_TRUE(high_future.IsReady());
    auto high_result = high_future.Take();
    ASSERT_TRUE(high_result->is_position());
    EXPECT_TRUE(high_result->get_position()->is_precise);
    EXPECT_EQ(high_result->get_position(),
              precise_position_result_->get_position());
  }
  EXPECT_FALSE(ProvidersStarted());

#if !BUILDFLAG(IS_ANDROID)
  // On Desktop, a low-accuracy client subscribing next must still receive a
  // coarsened position derived from the overridden `high_accuracy_result_`.
  // `OnClientsChanged()` skipped clearing `high_accuracy_result_` when
  // `high_sub` disconnected (0 active clients) because
  // `ignore_location_updates_` is true. Android does not derive low-accuracy
  // fixes from `high_accuracy_result_`.
  {
    TestFuture<mojom::GeopositionResultPtr> low_future;
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        low_callback;
    EXPECT_CALL(low_callback, Run)
        .WillOnce([&](const mojom::GeopositionResult& result) {
          low_future.SetValue(result.Clone());
        });
    base::CallbackListSubscription low_sub =
        provider()->AddLocationUpdateCallback(low_callback.Get(),
                                              /*enable_high_accuracy=*/false);
    ASSERT_TRUE(low_future.IsReady());
    auto low_result = low_future.Take();
    ASSERT_TRUE(low_result->is_position());
    EXPECT_FALSE(low_result->get_position()->is_precise);
    EXPECT_NE(low_result->get_position()->latitude,
              precise_position_result_->get_position()->latitude);
    EXPECT_GE(low_result->get_position()->accuracy, 2000.0);
  }
  EXPECT_FALSE(ProvidersStarted());
#endif
}

TEST_F(GeolocationProviderApproxGeoTest,
       OverrideLocationForTestingClearsStaleCaches) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  // 1. Override with a precise position.
  provider()->OverrideLocationForTesting(precise_position_result_->Clone());

#if BUILDFLAG(IS_ANDROID)
  // 2. Back-to-back override with an approximate position must clear the stale
  // `high_accuracy_result_`.
  provider()->OverrideLocationForTesting(approximate_position_result_->Clone());

  auto cached = provider()->GetCachedPosition();
  ASSERT_TRUE(cached);
  ASSERT_TRUE(cached->is_position());
  EXPECT_EQ(cached->get_position(),
            approximate_position_result_->get_position());

  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_callback;
  EXPECT_CALL(high_callback, Run).Times(0);
  base::CallbackListSubscription high_sub =
      provider()->AddLocationUpdateCallback(high_callback.Get(),
                                            /*enable_high_accuracy=*/true);
  EXPECT_TRUE(ProvidersStarted());
#else
  // 2. Subscribe and disconnect a low-accuracy client so `low_accuracy_result_`
  // caches the coarsened position for the first override.
  {
    TestFuture<mojom::GeopositionResultPtr> low_future1;
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        low_callback1;
    EXPECT_CALL(low_callback1, Run)
        .WillOnce([&](const mojom::GeopositionResult& result) {
          low_future1.SetValue(result.Clone());
        });
    base::CallbackListSubscription low_sub1 =
        provider()->AddLocationUpdateCallback(low_callback1.Get(),
                                              /*enable_high_accuracy=*/false);
    ASSERT_TRUE(low_future1.IsReady());
    auto low_result1 = low_future1.Take();
    ASSERT_TRUE(low_result1->is_position());
    EXPECT_FALSE(low_result1->get_position()->is_precise);
  }
  EXPECT_FALSE(ProvidersStarted());

  // 3. Back-to-back override with a moved precise position while no clients are
  // subscribed must clear the stale `low_accuracy_result_`.
  auto second_precise = precise_position_result_.Clone();
  second_precise->get_position()->latitude = 45.0;
  provider()->OverrideLocationForTesting(second_precise->Clone());

  auto cached = provider()->GetCachedPosition();
  ASSERT_TRUE(cached);
  ASSERT_TRUE(cached->is_position());
  EXPECT_TRUE(cached->get_position()->is_precise);
  EXPECT_EQ(cached->get_position(), second_precise->get_position());

  {
    TestFuture<mojom::GeopositionResultPtr> low_future2;
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        low_callback2;
    EXPECT_CALL(low_callback2, Run)
        .WillOnce([&](const mojom::GeopositionResult& result) {
          low_future2.SetValue(result.Clone());
        });
    base::CallbackListSubscription low_sub2 =
        provider()->AddLocationUpdateCallback(low_callback2.Get(),
                                              /*enable_high_accuracy=*/false);
    ASSERT_TRUE(low_future2.IsReady());
    auto low_result2 = low_future2.Take();
    ASSERT_TRUE(low_result2->is_position());
    EXPECT_FALSE(low_result2->get_position()->is_precise);
    EXPECT_GT(low_result2->get_position()->latitude, 40.0);
    EXPECT_GE(low_result2->get_position()->accuracy, 2000.0);
  }
  EXPECT_FALSE(ProvidersStarted());
#endif
}

TEST_F(GeolocationProviderApproxGeoTest,
       OverrideLocationForTestingIgnoresInFlightProviderUpdate) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_callback;
  EXPECT_CALL(high_callback, Run).Times(0);
  base::CallbackListSubscription high_sub =
      provider()->AddLocationUpdateCallback(high_callback.Get(),
                                            /*enable_high_accuracy=*/true);

  // Queue a provider update and flush only the geolocation thread so the update
  // is already posted to `main_task_runner_` before overriding.
  auto provider_result = precise_position_result_.Clone();
  provider_result->get_position()->latitude = 45.0;
  SendMockLocation(*provider_result);
  provider()->FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&high_callback);

  // Override on the main thread; the override must be delivered synchronously.
  TestFuture<mojom::GeopositionResultPtr> high_future;
  EXPECT_CALL(high_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        high_future.SetValue(result.Clone());
      });
  provider()->OverrideLocationForTesting(precise_position_result_->Clone());
  ASSERT_TRUE(high_future.IsReady());
  auto override_result = high_future.Take();
  ASSERT_TRUE(override_result->is_position());
  EXPECT_EQ(override_result->get_position(),
            precise_position_result_->get_position());
  testing::Mock::VerifyAndClearExpectations(&high_callback);

  // Neither the already-queued update nor a new provider update may clobber the
  // override when `main_task_runner_` drains.
  EXPECT_CALL(high_callback, Run).Times(0);
  SendMockLocation(*provider_result);
  TestFuture<void> flush_future;
  provider()->task_runner()->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                              flush_future.GetCallback());
  ASSERT_TRUE(flush_future.Wait());

  auto cached = provider()->GetCachedPosition();
  ASSERT_TRUE(cached);
  ASSERT_TRUE(cached->is_position());
  EXPECT_EQ(cached->get_position(), precise_position_result_->get_position());

  // Clearing the override must restore normal provider updates.
  testing::Mock::VerifyAndClearExpectations(&high_callback);
  provider()->OverrideLocationForTesting(nullptr);
  EXPECT_FALSE(provider()->GetCachedPosition());

  EXPECT_CALL(high_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        high_future.SetValue(result.Clone());
      });
  SendMockLocation(*provider_result);
  auto resumed = high_future.Take();
  ASSERT_TRUE(resumed->is_position());
  EXPECT_EQ(resumed->get_position(), provider_result->get_position());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(GeolocationProviderApproxGeoTest,
       AddLowAccuracyCallbackWithHighAccuracyCache) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  // 1. Send a precise location update to populate the high accuracy cache.
  TestFuture<mojom::GeopositionResultPtr> high_accuracy_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_accuracy_callback;
  EXPECT_CALL(high_accuracy_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        high_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription high_accuracy_subscription =
      provider()->AddLocationUpdateCallback(high_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/true);
  SendMockLocation(*precise_position_result_);
  EXPECT_TRUE(high_accuracy_future.Wait());
  EXPECT_TRUE(high_accuracy_future.Get()->get_position()->is_precise);

  // 2. Add a low accuracy callback. It should immediately receive a coarsened
  // position derived from the cached high accuracy result.
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_accuracy_callback;
  TestFuture<mojom::GeopositionResultPtr> low_accuracy_future;
  EXPECT_CALL(low_accuracy_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        low_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription low_accuracy_subscription =
      provider()->AddLocationUpdateCallback(low_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/false);
  auto low_result = low_accuracy_future.Take();
  EXPECT_TRUE(low_result->is_position());
  EXPECT_FALSE(low_result->get_position()->is_precise);
  EXPECT_NE(low_result->get_position()->latitude,
            precise_position_result_->get_position()->latitude);
  EXPECT_GE(low_result->get_position()->accuracy, 2000.0);

  // Verify GetCachedPosition() also returns this coarsened position.
  auto cached_result = provider()->GetCachedPosition();
  ASSERT_TRUE(cached_result);
  ASSERT_TRUE(cached_result->is_position());
  EXPECT_FALSE(cached_result->get_position()->is_precise);
  EXPECT_DOUBLE_EQ(cached_result->get_position()->latitude,
                   low_result->get_position()->latitude);
  EXPECT_DOUBLE_EQ(cached_result->get_position()->longitude,
                   low_result->get_position()->longitude);
}

TEST_F(GeolocationProviderApproxGeoTest,
       LowAccuracyDerivedFromHighAccuracyAfterErrorRecovery) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  // 1. High-accuracy client connects and receives a transient error.
  base::test::TestFuture<mojom::GeopositionResultPtr> high_accuracy_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_accuracy_callback;
  EXPECT_CALL(high_accuracy_callback, Run)
      .WillRepeatedly([&](const mojom::GeopositionResult& result) {
        high_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription high_accuracy_subscription =
      provider()->AddLocationUpdateCallback(high_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/true);
  SendMockLocation(*error_result_);
  auto error_result = high_accuracy_future.Take();
  EXPECT_TRUE(error_result->is_error());

  // 2. Provider recovers with a valid precise fix.
  SendMockLocation(*precise_position_result_);
  auto precise_result = high_accuracy_future.Take();
  EXPECT_TRUE(precise_result->is_position());
  EXPECT_TRUE(precise_result->get_position()->is_precise);

  ASSERT_TRUE(provider()->GetCachedPosition());
  ASSERT_TRUE(provider()->GetCachedPosition()->is_position());
  EXPECT_EQ(provider()->GetCachedPosition()->get_position(),
            precise_position_result_->get_position());

  // 3. Connect a low-accuracy client. It should immediately derive a coarsened
  // position from the active precise fix instead of receiving the stale error.
  base::test::TestFuture<mojom::GeopositionResultPtr> low_accuracy_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_accuracy_callback;
  EXPECT_CALL(low_accuracy_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        low_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription low_accuracy_subscription =
      provider()->AddLocationUpdateCallback(low_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/false);
  auto result = low_accuracy_future.Take();
  ASSERT_TRUE(result->is_position());
  EXPECT_FALSE(result->get_position()->is_precise);
  EXPECT_NE(result->get_position()->latitude,
            precise_position_result_->get_position()->latitude);
  EXPECT_GE(result->get_position()->accuracy, 2000.0);
}

// On Desktop with `kApproximateGeolocationPermission` enabled, low-accuracy
// sessions keep the provider running in precise mode so `high_accuracy_result_`
// is populated alongside the coarsened `low_accuracy_result_` and can be reused
// by joining high-accuracy clients without restarting the provider.
TEST_F(GeolocationProviderApproxGeoTest,
       HighAccuracyClientReusesPreciseCacheFromActiveLowAccuracySession) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  // 1. Subscribe only a low-accuracy client; on Desktop, the provider runs in
  // precise mode and caches both the precise fix and its coarsened version.
  TestFuture<mojom::GeopositionResultPtr> low_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_callback;
  EXPECT_CALL(low_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        low_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription low_sub =
      provider()->AddLocationUpdateCallback(low_callback.Get(),
                                            /*enable_high_accuracy=*/false);
  EXPECT_TRUE(GetIsRunningPrecise());

  SendMockLocation(*precise_position_result_);
  auto low_result = low_future.Take();
  ASSERT_TRUE(low_result->is_position());
  EXPECT_FALSE(low_result->get_position()->is_precise);
  EXPECT_NE(low_result->get_position()->latitude,
            precise_position_result_->get_position()->latitude);
  EXPECT_GE(low_result->get_position()->accuracy, 2000.0);

  // 2. A high-accuracy client joining while `low_sub` is active immediately
  // receives the cached precise fix.
  TestFuture<mojom::GeopositionResultPtr> high_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_callback;
  EXPECT_CALL(high_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        high_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription high_sub =
      provider()->AddLocationUpdateCallback(high_callback.Get(),
                                            /*enable_high_accuracy=*/true);
  EXPECT_TRUE(GetIsRunningPrecise());
  ASSERT_TRUE(high_future.IsReady());
  auto high_result = high_future.Take();
  ASSERT_TRUE(high_result->is_position());
  EXPECT_TRUE(high_result->get_position()->is_precise);
  EXPECT_EQ(high_result->get_position(),
            precise_position_result_->get_position());

  // 3. Disconnecting `high_sub` while `low_sub` remains active keeps the
  // provider in precise mode: `GetCachedPosition()` continues returning the
  // coarsened fix, and a subsequent high-accuracy client still receives the
  // live precise cache immediately.
  high_sub = {};
  EXPECT_TRUE(GetIsRunningPrecise());
  auto cached = provider()->GetCachedPosition();
  ASSERT_TRUE(cached);
  ASSERT_TRUE(cached->is_position());
  EXPECT_FALSE(cached->get_position()->is_precise);

  TestFuture<mojom::GeopositionResultPtr> high_future2;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_callback2;
  EXPECT_CALL(high_callback2, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        high_future2.SetValue(result.Clone());
      });
  base::CallbackListSubscription high_sub2 =
      provider()->AddLocationUpdateCallback(high_callback2.Get(),
                                            /*enable_high_accuracy=*/true);
  ASSERT_TRUE(high_future2.IsReady());
  EXPECT_EQ(high_future2.Take()->get_position(),
            precise_position_result_->get_position());

  // 4. Disconnecting all clients stops the provider and clears all caches.
  high_sub2 = {};
  low_sub = {};
  EXPECT_FALSE(ProvidersStarted());
  EXPECT_FALSE(GetIsRunningPrecise());
  EXPECT_FALSE(provider()->GetCachedPosition());
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
TEST_F(GeolocationProviderApproxGeoTest,
       CoarseFallbackDoesNotSatisfySubsequentHighAccuracyClient) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  // 1. High-accuracy client receives an approximate fallback (`is_precise =
  // false`), which is forwarded without storing it in `high_accuracy_result_`.
  TestFuture<mojom::GeopositionResultPtr> high_future1;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_callback1;
  EXPECT_CALL(high_callback1, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        high_future1.SetValue(result.Clone());
      });
  base::CallbackListSubscription high_sub1 =
      provider()->AddLocationUpdateCallback(high_callback1.Get(),
                                            /*enable_high_accuracy=*/true);
  EXPECT_TRUE(GetIsRunningPrecise());

  SendMockLocation(*approximate_position_result_);
  ASSERT_FALSE(high_future1.Take()->get_position()->is_precise);

  // 2. A second high-accuracy client subscribing while running in precise mode
  // must NOT synchronously receive the coarse fallback.
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_callback2;
  EXPECT_CALL(high_callback2, Run).Times(0);
  base::CallbackListSubscription high_sub2 =
      provider()->AddLocationUpdateCallback(high_callback2.Get(),
                                            /*enable_high_accuracy=*/true);
  EXPECT_TRUE(ProvidersStarted());

  // 3. Because no low-accuracy client was subscribed when the coarse fallback
  // arrived, `low_accuracy_result_` was not populated: neither
  // GetCachedPosition() nor a new low-accuracy subscriber receives it.
  EXPECT_FALSE(provider()->GetCachedPosition());

  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_callback;
  EXPECT_CALL(low_callback, Run).Times(0);
  base::CallbackListSubscription low_sub =
      provider()->AddLocationUpdateCallback(low_callback.Get(),
                                            /*enable_high_accuracy=*/false);
  EXPECT_TRUE(ProvidersStarted());
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(GeolocationProviderApproxGeoTest,
       ApproximateUpdatesDeliveredWithoutThrottling) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  TestFuture<mojom::GeopositionResultPtr> low_accuracy_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_accuracy_callback;
  EXPECT_CALL(low_accuracy_callback, Run)
      .WillRepeatedly([&](const mojom::GeopositionResult& result) {
        low_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription low_accuracy_subscription =
      provider()->AddLocationUpdateCallback(low_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/false);

  auto flush_geolocation_thread = [&]() {
    TestFuture<void> flush_future;
    provider()->task_runner()->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                                flush_future.GetCallback());
    ASSERT_TRUE(flush_future.Wait());
  };

#if BUILDFLAG(IS_ANDROID)
  // On Android, consecutive approximate fixes are delivered immediately without
  // advancing time.
  SendMockLocation(*approximate_position_result_);
  auto result1 = low_accuracy_future.Take();
  ASSERT_TRUE(result1->is_position());
  EXPECT_EQ(result1->get_position()->latitude,
            approximate_position_result_->get_position()->latitude);

  auto second_approx_result = approximate_position_result_.Clone();
  second_approx_result->get_position()->latitude = 5.0;
  SendMockLocation(*second_approx_result);
  flush_geolocation_thread();
  ASSERT_TRUE(low_accuracy_future.IsReady());
  auto result2 = low_accuracy_future.Take();
  ASSERT_TRUE(result2->is_position());
  EXPECT_EQ(result2->get_position()->latitude, 5.0);
#else
  // On Desktop, consecutive moved precise fixes immediately notify an active
  // low-accuracy subscriber with updated coarsened positions without advancing
  // time.
  TestFuture<mojom::GeopositionResultPtr> high_accuracy_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_accuracy_callback;
  EXPECT_CALL(high_accuracy_callback, Run)
      .WillRepeatedly([&](const mojom::GeopositionResult& result) {
        high_accuracy_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription high_accuracy_subscription =
      provider()->AddLocationUpdateCallback(high_accuracy_callback.Get(),
                                            /*enable_high_accuracy=*/true);

  SendMockLocation(*precise_position_result_);
  ASSERT_TRUE(high_accuracy_future.Take()->is_position());
  auto coarsened1 = low_accuracy_future.Take();
  ASSERT_TRUE(coarsened1->is_position());
  EXPECT_FALSE(coarsened1->get_position()->is_precise);
  EXPECT_GE(coarsened1->get_position()->accuracy, 2000.0);

  auto moved_precise_result = precise_position_result_.Clone();
  moved_precise_result->get_position()->latitude = 45.0;
  SendMockLocation(*moved_precise_result);
  flush_geolocation_thread();
  ASSERT_TRUE(high_accuracy_future.IsReady());
  EXPECT_DOUBLE_EQ(high_accuracy_future.Take()->get_position()->latitude, 45.0);
  ASSERT_TRUE(low_accuracy_future.IsReady());
  auto coarsened2 = low_accuracy_future.Take();
  ASSERT_TRUE(coarsened2->is_position());
  EXPECT_FALSE(coarsened2->get_position()->is_precise);
  EXPECT_NE(coarsened2->get_position()->latitude,
            coarsened1->get_position()->latitude);
  EXPECT_GE(coarsened2->get_position()->accuracy, 2000.0);
#endif  // BUILDFLAG(IS_ANDROID)
}

TEST_F(GeolocationProviderApproxGeoTest,
       LowAccuracyCacheClearedOnClientDisconnect) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  // 1. Subscribe a low-accuracy client, receive an initial fix, and disconnect.
  {
    base::test::TestFuture<mojom::GeopositionResultPtr> low_accuracy_future;
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        low_accuracy_callback;
    EXPECT_CALL(low_accuracy_callback, Run)
        .WillOnce([&](const mojom::GeopositionResult& result) {
          low_accuracy_future.SetValue(result.Clone());
        });
    base::CallbackListSubscription low_accuracy_subscription =
        provider()->AddLocationUpdateCallback(low_accuracy_callback.Get(),
                                              /*enable_high_accuracy=*/false);
#if BUILDFLAG(IS_ANDROID)
    SendMockLocation(*approximate_position_result_);
#else
    SendMockLocation(*precise_position_result_);
#endif
    ASSERT_TRUE(low_accuracy_future.Take()->is_position());
  }
  EXPECT_FALSE(ProvidersStarted());

  // 2. Cached approximate position is cleared immediately when no clients
  // remain.
  EXPECT_FALSE(provider()->GetCachedPosition());

  // 3. A new high-accuracy subscriber does not receive the prior cached
  // position and receives a fresh precise fix.
  {
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        high_accuracy_callback;
    EXPECT_CALL(high_accuracy_callback, Run).Times(0);
    base::CallbackListSubscription high_accuracy_subscription =
        provider()->AddLocationUpdateCallback(high_accuracy_callback.Get(),
                                              /*enable_high_accuracy=*/true);
    EXPECT_TRUE(GetIsRunningPrecise());
    EXPECT_TRUE(ProvidersStarted());

    TestFuture<mojom::GeopositionResultPtr> high_accuracy_future;
    EXPECT_CALL(high_accuracy_callback, Run)
        .WillOnce([&](const mojom::GeopositionResult& result) {
          high_accuracy_future.SetValue(result.Clone());
        });
    SendMockLocation(*precise_position_result_);
    auto high_result = high_accuracy_future.Take();
    ASSERT_TRUE(high_result->is_position());
    EXPECT_TRUE(high_result->get_position()->is_precise);
    EXPECT_EQ(high_result->get_position(),
              precise_position_result_->get_position());
  }
  EXPECT_FALSE(ProvidersStarted());
  EXPECT_FALSE(GetIsRunningPrecise());

  // An in-flight precise update arriving after all clients disconnect must not
  // re-populate `high_accuracy_result_`.
  SendMockLocation(*precise_position_result_);
  TestFuture<void> flush_future;
  provider()->task_runner()->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                              flush_future.GetCallback());
  ASSERT_TRUE(flush_future.Wait());
  EXPECT_FALSE(provider()->GetCachedPosition());

  // 4. A new low-accuracy subscriber also does not receive the prior position
  // and receives a fresh fix.
  {
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        low_accuracy_callback;
    EXPECT_CALL(low_accuracy_callback, Run).Times(0);
    base::CallbackListSubscription low_accuracy_subscription =
        provider()->AddLocationUpdateCallback(low_accuracy_callback.Get(),
                                              /*enable_high_accuracy=*/false);
#if BUILDFLAG(IS_ANDROID)
    EXPECT_FALSE(GetIsRunningPrecise());
#else
    EXPECT_TRUE(GetIsRunningPrecise());
#endif
    EXPECT_TRUE(ProvidersStarted());

    TestFuture<mojom::GeopositionResultPtr> low_accuracy_future;
    EXPECT_CALL(low_accuracy_callback, Run)
        .WillOnce([&](const mojom::GeopositionResult& result) {
          low_accuracy_future.SetValue(result.Clone());
        });
#if BUILDFLAG(IS_ANDROID)
    auto fresh_approx_result = approximate_position_result_.Clone();
    fresh_approx_result->get_position()->latitude = 5.0;
    SendMockLocation(*fresh_approx_result);
    auto low_result = low_accuracy_future.Take();
    ASSERT_TRUE(low_result->is_position());
    EXPECT_EQ(low_result->get_position()->latitude, 5.0);
#else
    auto fresh_precise_result = precise_position_result_.Clone();
    fresh_precise_result->get_position()->latitude = 45.0;
    SendMockLocation(*fresh_precise_result);
    auto low_result = low_accuracy_future.Take();
    ASSERT_TRUE(low_result->is_position());
    EXPECT_FALSE(low_result->get_position()->is_precise);
    EXPECT_GT(low_result->get_position()->latitude, 40.0);
    EXPECT_GE(low_result->get_position()->accuracy, 2000.0);
#endif
  }
  EXPECT_FALSE(ProvidersStarted());
}

TEST_F(GeolocationProviderApproxGeoTest,
       LowAccuracyCacheClearedWhenLowAccuracyClientsDisconnect) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  TestFuture<mojom::GeopositionResultPtr> high_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_callback;
  EXPECT_CALL(high_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        high_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription high_sub =
      provider()->AddLocationUpdateCallback(high_callback.Get(),
                                            /*enable_high_accuracy=*/true);

  TestFuture<mojom::GeopositionResultPtr> low_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_callback;
  EXPECT_CALL(low_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        low_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription low_sub =
      provider()->AddLocationUpdateCallback(low_callback.Get(),
                                            /*enable_high_accuracy=*/false);

#if BUILDFLAG(IS_ANDROID)
  SendMockLocation(*approximate_position_result_);
  ASSERT_TRUE(low_future.Take()->is_position());
  ASSERT_TRUE(high_future.Take()->is_position());

  // Disconnect the low-accuracy client while the high-accuracy client stays
  // active. `low_accuracy_result_` must be cleared.
  low_sub = {};
  EXPECT_TRUE(GetIsRunningPrecise());
  EXPECT_FALSE(provider()->GetCachedPosition());

  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_callback2;
  EXPECT_CALL(low_callback2, Run).Times(0);
  base::CallbackListSubscription low_sub2 =
      provider()->AddLocationUpdateCallback(low_callback2.Get(),
                                            /*enable_high_accuracy=*/false);
  EXPECT_TRUE(ProvidersStarted());
#else
  SendMockLocation(*precise_position_result_);
  ASSERT_TRUE(high_future.Take()->is_position());
  ASSERT_TRUE(low_future.Take()->is_position());

  auto cached_before = provider()->GetCachedPosition();
  ASSERT_TRUE(cached_before);
  ASSERT_TRUE(cached_before->is_position());
  EXPECT_FALSE(cached_before->get_position()->is_precise);

  // Disconnect the low-accuracy client while the high-accuracy client stays
  // active. `low_accuracy_result_` must be cleared so GetCachedPosition()
  // returns the active precise position rather than a frozen approximate fix.
  low_sub = {};
  auto cached_after = provider()->GetCachedPosition();
  ASSERT_TRUE(cached_after);
  ASSERT_TRUE(cached_after->is_position());
  EXPECT_TRUE(cached_after->get_position()->is_precise);
  EXPECT_EQ(cached_after->get_position(),
            precise_position_result_->get_position());
#endif
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(GeolocationProviderApproxGeoTest,
       ReentrantLowAccuracyDisconnectDuringConcurrentApproximateUpdate) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  TestFuture<mojom::GeopositionResultPtr> high_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_callback;
  EXPECT_CALL(high_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        high_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription high_sub =
      provider()->AddLocationUpdateCallback(high_callback.Get(),
                                            /*enable_high_accuracy=*/true);

  TestFuture<mojom::GeopositionResultPtr> low_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_callback;
  base::CallbackListSubscription low_sub;
  EXPECT_CALL(low_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        low_sub = {};
        low_future.SetValue(result.Clone());
      });
  low_sub = provider()->AddLocationUpdateCallback(
      low_callback.Get(), /*enable_high_accuracy=*/false);

  // Re-entrantly disconnecting `low_sub` inside `low_callback` clears
  // `low_accuracy_result_`, yet `high_callback` must still receive the
  // approximate update safely without crashing.
  SendMockLocation(*approximate_position_result_);
  auto low_result = low_future.Take();
  ASSERT_TRUE(low_result->is_position());
  EXPECT_EQ(low_result->get_position(),
            approximate_position_result_->get_position());
  auto high_result = high_future.Take();
  ASSERT_TRUE(high_result->is_position());
  EXPECT_EQ(high_result->get_position(),
            approximate_position_result_->get_position());
  EXPECT_FALSE(provider()->GetCachedPosition());
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(GeolocationProviderApproxGeoTest,
       TransientErrorClearedOnClientDisconnect) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  // 1. Subscribe a low-accuracy client and send an error.
  {
    base::test::TestFuture<mojom::GeopositionResultPtr> error_future;
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        error_callback;
    EXPECT_CALL(error_callback, Run)
        .WillOnce([&](const mojom::GeopositionResult& result) {
          error_future.SetValue(result.Clone());
        });
    base::CallbackListSubscription subscription =
        provider()->AddLocationUpdateCallback(error_callback.Get(),
                                              /*enable_high_accuracy=*/false);
    SendMockLocation(*error_result_);
    EXPECT_TRUE(error_future.Wait());
    EXPECT_TRUE(error_future.Get()->is_error());
  }

  // 2. All clients disconnected. Verify error in low_accuracy_result_ was
  // cleared so a subsequent subscriber in a new session does not receive the
  // stale error.
  EXPECT_FALSE(provider()->GetCachedPosition());
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      new_callback;
  EXPECT_CALL(new_callback, Run).Times(0);
  base::CallbackListSubscription new_subscription =
      provider()->AddLocationUpdateCallback(new_callback.Get(),
                                            /*enable_high_accuracy=*/false);
  EXPECT_TRUE(ProvidersStarted());
}

TEST_F(GeolocationProviderApproxGeoTest, StaleErrorClearedOnPositionRecovery) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  // 1. Low-accuracy client receives an error, then recovers with a valid
  // position while no high-accuracy client is subscribed.
  {
    TestFuture<mojom::GeopositionResultPtr> low_future;
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        low_callback;
    EXPECT_CALL(low_callback, Run)
        .WillRepeatedly([&](const mojom::GeopositionResult& result) {
          low_future.SetValue(result.Clone());
        });
    base::CallbackListSubscription low_sub =
        provider()->AddLocationUpdateCallback(low_callback.Get(),
                                              /*enable_high_accuracy=*/false);

    SendMockLocation(*error_result_);
    EXPECT_TRUE(low_future.Take()->is_error());

#if BUILDFLAG(IS_ANDROID)
    const auto& recovery_position = *approximate_position_result_;
#else
    const auto& recovery_position = *precise_position_result_;
#endif
    SendMockLocation(recovery_position);
    ASSERT_TRUE(low_future.Take()->is_position());

    // A newly added high-accuracy client must synchronously receive the
    // recovered position rather than a stale error in `high_accuracy_result_`.
    TestFuture<mojom::GeopositionResultPtr> high_future;
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        high_callback;
    EXPECT_CALL(high_callback, Run)
        .WillOnce([&](const mojom::GeopositionResult& result) {
          high_future.SetValue(result.Clone());
        });
    base::CallbackListSubscription high_sub =
        provider()->AddLocationUpdateCallback(high_callback.Get(),
                                              /*enable_high_accuracy=*/true);
    ASSERT_TRUE(high_future.IsReady());
    auto high_result = high_future.Take();
    ASSERT_TRUE(high_result->is_position());
    EXPECT_EQ(high_result->get_position(), recovery_position.get_position());
  }
  EXPECT_FALSE(ProvidersStarted());
  provider()->clear_cached_positions_for_testing();

  // 2. High-accuracy client receives an error, then recovers with a precise
  // position while no low-accuracy client is subscribed.
  TestFuture<mojom::GeopositionResultPtr> high_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_callback;
  EXPECT_CALL(high_callback, Run)
      .WillRepeatedly([&](const mojom::GeopositionResult& result) {
        high_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription high_sub =
      provider()->AddLocationUpdateCallback(high_callback.Get(),
                                            /*enable_high_accuracy=*/true);

  SendMockLocation(*error_result_);
  EXPECT_TRUE(high_future.Take()->is_error());

  SendMockLocation(*precise_position_result_);
  ASSERT_TRUE(high_future.Take()->is_position());

  // GetCachedPosition() must return the recovered precise position rather than
  // a stale error in `low_accuracy_result_`.
  ASSERT_TRUE(provider()->GetCachedPosition());
  ASSERT_TRUE(provider()->GetCachedPosition()->is_position());
  EXPECT_EQ(provider()->GetCachedPosition()->get_position(),
            precise_position_result_->get_position());

#if BUILDFLAG(IS_ANDROID)
  // On Android, a newly added low-accuracy client must not synchronously
  // receive the stale error while waiting for an OS approximate fix.
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_callback;
  EXPECT_CALL(low_callback, Run).Times(0);
  base::CallbackListSubscription low_sub =
      provider()->AddLocationUpdateCallback(low_callback.Get(),
                                            /*enable_high_accuracy=*/false);
  EXPECT_TRUE(ProvidersStarted());
#endif
}

TEST_F(GeolocationProviderApproxGeoTest,
       CachedErrorPreservedAcrossPartialClientTransitions) {
  SetFakeLocationProviderManager();
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  // 1. Subscribe a high-accuracy client and broadcast an error.
  TestFuture<mojom::GeopositionResultPtr> high_future1;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_callback1;
  EXPECT_CALL(high_callback1, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        high_future1.SetValue(result.Clone());
      });
  base::CallbackListSubscription high_sub1 =
      provider()->AddLocationUpdateCallback(high_callback1.Get(),
                                            /*enable_high_accuracy=*/true);

  SendMockLocation(*error_result_);
  auto high_err1 = high_future1.Take();
  ASSERT_TRUE(high_err1->is_error());
  EXPECT_EQ(high_err1->get_error(), error_result_->get_error());

  auto expect_cached_error = [&](bool enable_high_accuracy) {
    mojom::GeopositionResultPtr received;
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        callback;
    EXPECT_CALL(callback, Run)
        .WillOnce([&](const mojom::GeopositionResult& result) {
          received = result.Clone();
        });
    base::CallbackListSubscription sub = provider()->AddLocationUpdateCallback(
        callback.Get(), enable_high_accuracy);
    ASSERT_TRUE(received);
    ASSERT_TRUE(received->is_error());
    EXPECT_EQ(received->get_error(), error_result_->get_error());
  };

  // 2. Adding and removing a second high-accuracy client while
  // `low_accuracy_callbacks_` is empty must not wipe `low_accuracy_result_`.
  ASSERT_NO_FATAL_FAILURE(expect_cached_error(/*enable_high_accuracy=*/true));

  // 3. A low-accuracy client joining must synchronously receive the cached
  // error (and on Android, switching to approximate mode must not wipe
  // `high_accuracy_result_`). Its disconnect while `high_sub1` stays active
  // must not wipe `low_accuracy_result_`.
  ASSERT_NO_FATAL_FAILURE(expect_cached_error(/*enable_high_accuracy=*/false));

  // 4. Verify both caches preserved the error after the partial disconnect and
  // Android approximate-to-precise transition.
  ASSERT_NO_FATAL_FAILURE(expect_cached_error(/*enable_high_accuracy=*/false));
  EXPECT_TRUE(GetIsRunningPrecise());
  ASSERT_NO_FATAL_FAILURE(expect_cached_error(/*enable_high_accuracy=*/true));

  high_sub1 = {};
  EXPECT_FALSE(ProvidersStarted());
}

#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
TEST_F(GeolocationProviderTest, StartProviderAfterSystemPermissionGranted) {
  SetFakeLocationProviderManager();

  // The default system permission state is kUndetermined. Adding a location
  // callback should not start provider and the callback should not be
  // called.
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      mock_callback;
  EXPECT_CALL(mock_callback, Run).Times(0);
  base::CallbackListSubscription subscription =
      provider()->AddLocationUpdateCallback(mock_callback.Get(),
                                            /*enable_high_accuracy=*/true);

  // Verify that the provider hasn't started yet due to permission is not
  // granted.
  EXPECT_FALSE(ProvidersStarted());

  // Simulate system permission being granted. Provider should now be active.
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);
  EXPECT_TRUE(ProvidersStarted());

  TestFuture<mojom::GeopositionResultPtr> future;
  EXPECT_CALL(mock_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        future.SetValue(result.Clone());
      });

  // Trigger a location update with the sample data.
  SendMockLocation(*position_result1_);

  // Verify that the mock observer received the correct update.
  EXPECT_EQ(future.Get()->get_position(), position_result1_->get_position());

  subscription = {};
  EXPECT_FALSE(ProvidersStarted());
}

TEST_F(GeolocationProviderTest, AddCallbackWhenSystemPermissionDenied) {
  // Unlike `AddCallbackWhenInitializedWithSystemPermissionDenied`, calling
  // `SetFakeLocationProviderManager()` first instantiates `provider()` while
  // system permission is `kNotDetermined`, so the subsequent
  // `SetSystemPermission(kDenied)` triggers `OnSystemPermissionUpdated()` to
  // cache the permission denied error before any callback is registered.
  SetFakeLocationProviderManager();

  // Set system permission state from kUndetermined to kDenied.
  SetSystemPermission(LocationSystemPermissionStatus::kDenied);

  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      mock_callback;
  TestFuture<mojom::GeopositionResultPtr> future;

  // Expect that the callback should be invoked with permission denied error
  // when subscription is created.
  EXPECT_CALL(mock_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        future.SetValue(result.Clone());
      });

  base::CallbackListSubscription subscription =
      provider()->AddLocationUpdateCallback(mock_callback.Get(),
                                            /*enable_high_accuracy=*/true);

  // Verify that callback should be invoked with permission denied error and
  // provider is not started.
  EXPECT_EQ(future.Take()->get_error(), error_result_->get_error());
  EXPECT_FALSE(ProvidersStarted());
}

TEST_F(GeolocationProviderTest,
       AddCallbackWhenInitializedWithSystemPermissionDenied) {
  // Set system permission to kDenied BEFORE `provider()` is first instantiated,
  // so `GeolocationProviderImpl` initializes with `system_permission_status_`
  // already set to `kDenied` (and without `OnSystemPermissionUpdated()` having
  // been called on it).
  SetSystemPermission(LocationSystemPermissionStatus::kDenied);
  SetFakeLocationProviderManager();

  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      mock_callback;
  TestFuture<mojom::GeopositionResultPtr> future;

  EXPECT_CALL(mock_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        future.SetValue(result.Clone());
      });

  base::CallbackListSubscription subscription =
      provider()->AddLocationUpdateCallback(mock_callback.Get(),
                                            /*enable_high_accuracy=*/true);

  EXPECT_EQ(future.Take()->get_error(), error_result_->get_error());
  EXPECT_FALSE(ProvidersStarted());
}

TEST_F(GeolocationProviderTest, AddCallbackOnPermissionGrantAfterDenied) {
  SetFakeLocationProviderManager();

  // Initially set system permission to denied, then grant it.
  SetSystemPermission(LocationSystemPermissionStatus::kDenied);
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      mock_callback;

  // Expect that the observer should NOT be notified with permission denied
  // error because the cached |result_| should has been cleared when system
  // permission state changed from kDenied to kAllowed.
  EXPECT_CALL(mock_callback, Run).Times(0);
  base::CallbackListSubscription subscription =
      provider()->AddLocationUpdateCallback(mock_callback.Get(),
                                            /*enable_high_accuracy=*/true);
  base::RunLoop().RunUntilIdle();

  // Expect that the observer is notified now when location update is simulated.
  // TestFuture<mojom::GeopositionResultPtr> future;
  TestFuture<mojom::GeopositionResultPtr> future;
  EXPECT_CALL(mock_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        future.SetValue(result.Clone());
      });

  //  Now simulate a location update and expect that position result to be
  //  equal.
  SendMockLocation(*position_result1_);
  EXPECT_EQ(future.Get()->get_position(), position_result1_->get_position());
}

TEST_F(GeolocationProviderTest,
       ReportPermissionDeniedOnSystemPermissionDenied) {
  SetFakeLocationProviderManager();

  // Set system permission state from kUndetermined to kAllowed.
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      mock_callback;
  base::CallbackListSubscription subscription =
      provider()->AddLocationUpdateCallback(mock_callback.Get(),
                                            /*enable_high_accuracy=*/true);

  // Verify that provider is started when subscription is created when system
  // permission is granted.
  EXPECT_TRUE(ProvidersStarted());

  TestFuture<mojom::GeopositionResultPtr> position_future;
  EXPECT_CALL(mock_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        position_future.SetValue(result.Clone());
      });

  // Simulate a location update and expect that position result to be equal.
  SendMockLocation(*position_result1_);
  EXPECT_EQ(position_future.Get()->get_position(),
            position_result1_->get_position());

  TestFuture<mojom::GeopositionResultPtr> error_future;

  // Set system permission state from kAllowed to kDenied. Expect that callback
  // is invoked with permission denied error.
  EXPECT_CALL(mock_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        error_future.SetValue(result.Clone());
      });
  SetSystemPermission(LocationSystemPermissionStatus::kDenied);
  EXPECT_EQ(error_future.Get()->get_error(), error_result_->get_error());

  // Clear subscription and expect that provider is stopped.
  subscription = {};
  EXPECT_FALSE(ProvidersStarted());
}

TEST_F(GeolocationProviderTest,
       SystemPermissionAllowedAfterSystemPermissionDenied) {
  SetFakeLocationProviderManager();

  // Set system permission state from kUndetermined to kDenied.
  SetSystemPermission(LocationSystemPermissionStatus::kDenied);

  TestFuture<mojom::GeopositionResultPtr> error_future;

  // Create 1st callback and expected to be invoked with permission
  // denied error when system permission is denied.
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      mock_callback1;
  EXPECT_CALL(mock_callback1, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        error_future.SetValue(result.Clone());
      });

  base::CallbackListSubscription subscription1 =
      provider()->AddLocationUpdateCallback(mock_callback1.Get(),
                                            /*enable_high_accuracy=*/true);
  EXPECT_EQ(error_future.Get()->get_error(), error_result_->get_error());
  subscription1 = {};
  EXPECT_FALSE(ProvidersStarted());

  // Set system permission state from kDenied to kAllowed.
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);

  // Created 2nd callback and subscription after system permission is set to
  // kAllowed.
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      mock_callback2;
  base::CallbackListSubscription subscription2 =
      provider()->AddLocationUpdateCallback(mock_callback2.Get(),
                                            /*enable_high_accuracy=*/true);

  // Verify that provider is started when subscription2 is created when system
  // permission is granted.
  EXPECT_TRUE(ProvidersStarted());

  TestFuture<mojom::GeopositionResultPtr> position_future;
  EXPECT_CALL(mock_callback2, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        position_future.SetValue(result.Clone());
      });

  // Simulate a location update and expect that position result to be equal.
  SendMockLocation(*position_result1_);
  EXPECT_EQ(position_future.Get()->get_position(),
            position_result1_->get_position());

  subscription2 = {};
  EXPECT_FALSE(ProvidersStarted());
}

TEST_F(GeolocationProviderApproxGeoTest,
       SystemPermissionDeniedAndGrantedCaches) {
  // 1. Set system permission to kDenied before initializing the manager to
  // isolate OnClientsChanged() error caching when initialized in kDenied.
  SetSystemPermission(LocationSystemPermissionStatus::kDenied);
  SetFakeLocationProviderManager();

  {
    TestFuture<mojom::GeopositionResultPtr> low_error_future;
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        low_callback;
    EXPECT_CALL(low_callback, Run)
        .WillOnce([&](const mojom::GeopositionResult& result) {
          low_error_future.SetValue(result.Clone());
        });
    base::CallbackListSubscription sub =
        provider()->AddLocationUpdateCallback(low_callback.Get(),
                                              /*enable_high_accuracy=*/false);
    EXPECT_EQ(low_error_future.Get()->get_error(), error_result_->get_error());
  }

  {
    TestFuture<mojom::GeopositionResultPtr> high_error_future;
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        high_callback;
    EXPECT_CALL(high_callback, Run)
        .WillOnce([&](const mojom::GeopositionResult& result) {
          high_error_future.SetValue(result.Clone());
        });
    base::CallbackListSubscription sub =
        provider()->AddLocationUpdateCallback(high_callback.Get(),
                                              /*enable_high_accuracy=*/true);
    EXPECT_EQ(high_error_future.Get()->get_error(), error_result_->get_error());
  }

  // 2. With 0 active clients, transition kAllowed -> kDenied so
  // OnSystemPermissionUpdated(kDenied) caches the error without any client
  // disconnect occurring afterward, then transition kDenied -> kAllowed to
  // isolate OnSystemPermissionUpdated(kAllowed) clearing all cached errors.
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);
  SetSystemPermission(LocationSystemPermissionStatus::kDenied);
  ASSERT_TRUE(provider()->GetCachedPosition());
  EXPECT_TRUE(provider()->GetCachedPosition()->is_error());

  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);
  EXPECT_FALSE(provider()->GetCachedPosition());

  {
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        low_callback;
    EXPECT_CALL(low_callback, Run).Times(0);
    base::CallbackListSubscription sub =
        provider()->AddLocationUpdateCallback(low_callback.Get(),
                                              /*enable_high_accuracy=*/false);
    EXPECT_TRUE(ProvidersStarted());
  }
  {
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        high_callback;
    EXPECT_CALL(high_callback, Run).Times(0);
    base::CallbackListSubscription sub =
        provider()->AddLocationUpdateCallback(high_callback.Get(),
                                              /*enable_high_accuracy=*/true);
    EXPECT_TRUE(ProvidersStarted());
  }
}

TEST_F(GeolocationProviderApproxGeoTest,
       AccuracyModePreservedAcrossSystemPermissionGrant) {
  SetFakeLocationProviderManager();
  auto get_provider_state = [&]() {
    TestFuture<mojom::GeolocationDiagnostics::ProviderState> state_future;
    provider()->task_runner()->PostTaskAndReplyWithResult(
        FROM_HERE,
        base::BindOnce(&FakeLocationProvider::state,
                       base::Unretained(location_provider_manager())),
        state_future.GetCallback());
    return state_future.Get();
  };

  // 1. Subscribe a high-accuracy client while OS permission is kNotDetermined,
  // then grant kAllowed. The provider must start in high-accuracy mode.
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      high_callback;
  EXPECT_CALL(high_callback, Run).Times(0);
  base::CallbackListSubscription high_sub =
      provider()->AddLocationUpdateCallback(high_callback.Get(),
                                            /*enable_high_accuracy=*/true);
  EXPECT_TRUE(GetIsRunningPrecise());
  EXPECT_FALSE(ProvidersStarted());

  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);
  EXPECT_EQ(get_provider_state(),
            mojom::GeolocationDiagnostics::ProviderState::kHighAccuracy);

  // 2. Deny OS permission, disconnect the high-accuracy client (resetting
  // `is_running_precise_` to false), and subscribe a low-accuracy client while
  // OS permission is kDenied. On Desktop with
  // `kApproximateGeolocationPermission` enabled, `OnClientsChanged()` must
  // still set `is_running_precise_` to true before returning early on kDenied
  // so granting kAllowed starts the provider in high-accuracy mode.
  TestFuture<mojom::GeopositionResultPtr> denied_future;
  EXPECT_CALL(high_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        denied_future.SetValue(result.Clone());
      });
  SetSystemPermission(LocationSystemPermissionStatus::kDenied);
  EXPECT_TRUE(denied_future.Take()->is_error());
  high_sub = {};
  EXPECT_FALSE(GetIsRunningPrecise());
  EXPECT_FALSE(ProvidersStarted());

  TestFuture<mojom::GeopositionResultPtr> low_error_future;
  base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
      low_callback;
  EXPECT_CALL(low_callback, Run)
      .WillOnce([&](const mojom::GeopositionResult& result) {
        low_error_future.SetValue(result.Clone());
      });
  base::CallbackListSubscription low_sub =
      provider()->AddLocationUpdateCallback(low_callback.Get(),
                                            /*enable_high_accuracy=*/false);
  EXPECT_TRUE(low_error_future.Take()->is_error());
  EXPECT_TRUE(GetIsRunningPrecise());
  EXPECT_FALSE(ProvidersStarted());

  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);
  EXPECT_EQ(get_provider_state(),
            mojom::GeolocationDiagnostics::ProviderState::kHighAccuracy);
}

TEST_F(GeolocationProviderApproxGeoTest,
       SystemPermissionAllowedAfterUndeterminedClearsErrorCache) {
  SetFakeLocationProviderManager();

  // Transition kAllowed -> kNotDetermined with 0 active clients so
  // OnSystemPermissionUpdated(kNotDetermined) caches kPermissionDenied.
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);
  SetSystemPermission(LocationSystemPermissionStatus::kNotDetermined);
  ASSERT_TRUE(provider()->GetCachedPosition());
  EXPECT_TRUE(provider()->GetCachedPosition()->is_error());

  // Transitioning kNotDetermined -> kAllowed must clear the cached error slots.
  SetSystemPermission(LocationSystemPermissionStatus::kAllowed);
  EXPECT_FALSE(provider()->GetCachedPosition());

  {
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        low_callback;
    EXPECT_CALL(low_callback, Run).Times(0);
    base::CallbackListSubscription sub =
        provider()->AddLocationUpdateCallback(low_callback.Get(),
                                              /*enable_high_accuracy=*/false);
    EXPECT_TRUE(ProvidersStarted());
  }
  {
    base::MockCallback<GeolocationProviderImpl::LocationUpdateCallback>
        high_callback;
    EXPECT_CALL(high_callback, Run).Times(0);
    base::CallbackListSubscription sub =
        provider()->AddLocationUpdateCallback(high_callback.Get(),
                                              /*enable_high_accuracy=*/true);
    EXPECT_TRUE(ProvidersStarted());
  }
}
#endif  // BUILDFLAG(IS_APPLE) ||
        // BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)

}  // namespace device
