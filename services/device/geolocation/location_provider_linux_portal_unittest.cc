// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/device/geolocation/location_provider_linux_portal.h"

#include <memory>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/dbus/utils/variant.h"
#include "components/dbus/xdg/portal.h"
#include "dbus/message.h"
#include "dbus/mock_bus.h"
#include "dbus/mock_object_proxy.h"
#include "dbus/object_path.h"
#include "services/device/geolocation/geolocation_provider_impl.h"
#include "services/device/public/mojom/geoposition.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

constexpr char kErrorCodeHistogram[] =
    "Geolocation.LocationProviderLinuxPortal.ErrorCode";
constexpr char kSessionResultHistogram[] =
    "Geolocation.LocationProviderLinuxPortal.SessionResult";

using ::testing::_;
using ::testing::AtLeast;
using ::testing::Return;
using ::testing::SaveArg;

constexpr char kPortalServiceName[] = "org.freedesktop.portal.Desktop";
constexpr char kPortalObjectPath[] = "/org/freedesktop/portal/desktop";
constexpr char kLocationInterface[] = "org.freedesktop.portal.Location";

constexpr char kRequestInterface[] = "org.freedesktop.portal.Request";

class LocationProviderLinuxPortalTest : public testing::Test {
 public:
  LocationProviderLinuxPortalTest()
      : mock_bus_(base::MakeRefCounted<dbus::MockBus>(dbus::Bus::Options())),
        mock_portal_proxy_(base::MakeRefCounted<dbus::MockObjectProxy>(
            mock_bus_.get(),
            kPortalServiceName,
            dbus::ObjectPath(kPortalObjectPath))) {
    dbus_xdg::SetPortalStateForTesting(
        dbus_xdg::PortalRegistrarState::kSuccess);

    ON_CALL(*mock_bus_, GetOriginTaskRunner()).WillByDefault([this] {
      return origin_task_runner_.get();
    });

    // The bus may only be used on its origin sequence.
    ON_CALL(*mock_bus_, AssertOnOriginThread()).WillByDefault([this] {
      EXPECT_TRUE(origin_task_runner_->RunsTasksInCurrentSequence());
    });
    ON_CALL(*mock_bus_, GetObjectProxy(kPortalServiceName, _))
        .WillByDefault(Return(mock_portal_proxy_.get()));

    ON_CALL(*mock_portal_proxy_,
            ConnectToSignal(kLocationInterface, "LocationUpdated", _, _))
        .WillByDefault(SaveArg<2>(&location_updated_callback_));

    ON_CALL(*mock_portal_proxy_,
            ConnectToSignal(kRequestInterface, "Response", _, _))
        .WillByDefault(
            [this](const std::string& interface_name,
                   const std::string& signal_name,
                   dbus::ObjectProxy::SignalCallback signal_callback,
                   dbus::ObjectProxy::OnConnectedCallback connected_callback) {
              response_signal_callback_ = std::move(signal_callback);
              std::move(connected_callback)
                  .Run(interface_name, signal_name, true);
            });

    ON_CALL(*mock_portal_proxy_, CallMethodWithErrorResponse(_, _, _))
        .WillByDefault(
            [this](dbus::MethodCall* call, int timeout_ms,
                   dbus::ObjectProxy::ResponseOrErrorCallback callback) {
              if (call->GetMember() == "CreateSession") {
                ++create_session_count_;
                create_session_callback_ = std::move(callback);
              } else if (call->GetMember() == "Start") {
                start_callback_ = std::move(callback);
              } else if (call->GetMember() == "Register") {
                auto response = dbus::Response::CreateEmpty();
                std::move(callback).Run(response.get(), nullptr);
              }
            });
  }

  ~LocationProviderLinuxPortalTest() override = default;

  // A destroyed provider deletes its D-Bus client asynchronously on the bus
  // origin sequence; run that while the mocks are still alive.
  void TearDown() override {
    RunOnOriginSequence(base::DoNothing());
    // The registrar is global and may still hold `mock_bus_`.
    dbus_xdg::SetPortalStateForTesting(dbus_xdg::PortalRegistrarState::kIdle);
  }

 protected:
  // Runs `task` on the bus origin sequence once everything already posted there
  // has run, and waits for it and for the results it posts back. The Simulate*
  // helpers below use it, so tests need no explicit waits.
  void RunOnOriginSequence(base::OnceClosure task) {
    base::RunLoop run_loop;
    origin_task_runner_->PostTaskAndReply(FROM_HERE, std::move(task),
                                          run_loop.QuitClosure());
    run_loop.Run();
  }

  void SimulateCreateSessionResponse(const std::string& session_path) {
    RunOnOriginSequence(base::BindLambdaForTesting([&] {
      if (create_session_callback_.is_null()) {
        return;
      }
      auto response = dbus::Response::CreateEmpty();
      dbus::MessageWriter writer(response.get());
      writer.AppendObjectPath(dbus::ObjectPath(session_path));
      std::move(create_session_callback_).Run(response.get(), nullptr);
    }));
  }

  void SimulateCreateSessionFailure() {
    RunOnOriginSequence(base::BindLambdaForTesting([&] {
      ASSERT_FALSE(create_session_callback_.is_null());
      std::move(create_session_callback_).Run(nullptr, nullptr);
    }));
  }

  void SimulateCreateSessionError(const std::string& error_name) {
    RunOnOriginSequence(base::BindLambdaForTesting([&] {
      ASSERT_FALSE(create_session_callback_.is_null());
      dbus::MethodCall call(kLocationInterface, "CreateSession");
      call.SetSerial(1);
      auto error = dbus::ErrorResponse::FromMethodCall(&call, error_name, "");
      std::move(create_session_callback_).Run(nullptr, error.get());
    }));
  }

  void SimulateStartResponse(const std::string& handle_path) {
    RunOnOriginSequence(base::BindLambdaForTesting([&] {
      if (start_callback_.is_null()) {
        return;
      }
      auto response = dbus::Response::CreateEmpty();
      dbus::MessageWriter writer(response.get());
      writer.AppendObjectPath(dbus::ObjectPath(handle_path));
      std::move(start_callback_).Run(response.get(), nullptr);
    }));
  }

  void SimulateStartSignalResponse(uint32_t response_code) {
    RunOnOriginSequence(base::BindLambdaForTesting([&] {
      ASSERT_FALSE(response_signal_callback_.is_null());
      dbus::Signal signal(kRequestInterface, "Response");
      dbus::MessageWriter writer(&signal);
      writer.AppendUint32(response_code);
      dbus::MessageWriter dict_writer(nullptr);
      writer.OpenArray("{sv}", &dict_writer);
      writer.CloseContainer(&dict_writer);
      response_signal_callback_.Run(&signal);
    }));
  }

  void SimulateLocationUpdated(const std::string& session_path,
                               double latitude,
                               double longitude,
                               double accuracy) {
    RunOnOriginSequence(base::BindLambdaForTesting([&] {
      EmitLocationUpdated(session_path, latitude, longitude, accuracy);
    }));
  }

  // Delivers a LocationUpdated signal on the current sequence without waiting
  // for the result the client posts back. Must run on the origin sequence.
  void EmitLocationUpdated(const std::string& session_path,
                           double latitude,
                           double longitude,
                           double accuracy) {
    if (location_updated_callback_.is_null()) {
      return;
    }
    dbus::Signal signal(kLocationInterface, "LocationUpdated");
    dbus::MessageWriter writer(&signal);
    writer.AppendObjectPath(dbus::ObjectPath(session_path));

    dbus::MessageWriter dict_writer(nullptr);
    writer.OpenArray("{sv}", &dict_writer);

    auto append_double_entry = [&](const std::string& key, double val) {
      dbus::MessageWriter entry_writer(nullptr);
      dict_writer.OpenDictEntry(&entry_writer);
      entry_writer.AppendString(key);
      entry_writer.AppendVariantOfDouble(val);
      dict_writer.CloseContainer(&entry_writer);
    };

    append_double_entry("Latitude", latitude);
    append_double_entry("Longitude", longitude);
    append_double_entry("Accuracy", accuracy);

    writer.CloseContainer(&dict_writer);

    location_updated_callback_.Run(&signal);
  }

  base::test::TaskEnvironment task_environment_;
  scoped_refptr<base::SequencedTaskRunner> origin_task_runner_ =
      base::SequencedTaskRunner::GetCurrentDefault();
  scoped_refptr<dbus::MockBus> mock_bus_;
  scoped_refptr<dbus::MockObjectProxy> mock_portal_proxy_;

  dbus::ObjectProxy::ResponseOrErrorCallback create_session_callback_;
  dbus::ObjectProxy::ResponseOrErrorCallback start_callback_;
  dbus::ObjectProxy::SignalCallback location_updated_callback_;
  dbus::ObjectProxy::SignalCallback response_signal_callback_;
  int create_session_count_ = 0;
};

TEST_F(LocationProviderLinuxPortalTest, CreateSessionAndStart) {
  base::HistogramTester histogram_tester;
  device::LocationProviderLinuxPortal provider(origin_task_runner_, mock_bus_);

  base::test::TestFuture<const device::LocationProvider*,
                         device::mojom::GeopositionResultPtr>
      location_update_future;
  provider.SetUpdateCallback(location_update_future.GetRepeatingCallback());

  provider.StartProvider(/*high_accuracy=*/true);
  provider.OnPermissionGranted();

  SimulateCreateSessionResponse("/org/freedesktop/portal/desktop/session/1");
  task_environment_.RunUntilIdle();
  SimulateStartResponse("/org/freedesktop/portal/desktop/request/1");

  SimulateLocationUpdated("/org/freedesktop/portal/desktop/session/1", 37.7749,
                          -122.4194, 10.0);

  auto [prov, result] = location_update_future.Take();
  ASSERT_TRUE(result->is_position());
  EXPECT_DOUBLE_EQ(result->get_position()->latitude, 37.7749);
  EXPECT_DOUBLE_EQ(result->get_position()->longitude, -122.4194);
  EXPECT_NE(provider.GetPosition(), nullptr);

  provider.StopProvider();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return histogram_tester.GetAllSamples(kSessionResultHistogram).size() == 1;
  }));
  histogram_tester.ExpectUniqueSample(kSessionResultHistogram, /*kSuccess*/ 0,
                                      1);
  histogram_tester.ExpectTotalCount(kErrorCodeHistogram, 0);
}

TEST_F(LocationProviderLinuxPortalTest, RecreateSessionOnAccuracyChange) {
  device::LocationProviderLinuxPortal provider(origin_task_runner_, mock_bus_);

  provider.StartProvider(/*high_accuracy=*/true);
  SimulateCreateSessionResponse("/org/freedesktop/portal/desktop/session/1");
  task_environment_.RunUntilIdle();
  SimulateStartResponse("/org/freedesktop/portal/desktop/request/1");

  // Now change the accuracy.
  provider.StartProvider(/*high_accuracy=*/false);

  // This should trigger recreation. Simulate the new responses.
  SimulateCreateSessionResponse("/org/freedesktop/portal/desktop/session/2");
  task_environment_.RunUntilIdle();
  SimulateStartResponse("/org/freedesktop/portal/desktop/request/2");

  provider.OnPermissionGranted();
  base::test::TestFuture<const device::LocationProvider*,
                         device::mojom::GeopositionResultPtr>
      location_update_future;
  provider.SetUpdateCallback(location_update_future.GetRepeatingCallback());

  SimulateLocationUpdated("/org/freedesktop/portal/desktop/session/2", 37.7749,
                          -122.4194, 10.0);

  auto [prov, result] = location_update_future.Take();
  ASSERT_TRUE(result->is_position());
  EXPECT_DOUBLE_EQ(result->get_position()->latitude, 37.7749);
}

// Checks that a result from a session the provider already replaced is dropped
// instead of reported. Session 1 fails, and its error is posted back but not
// yet run when the provider restarts with a new accuracy. Only session 2's
// position must reach the update callback.
TEST_F(LocationProviderLinuxPortalTest, IgnoresResultsFromPreviousSession) {
  device::LocationProviderLinuxPortal provider(origin_task_runner_, mock_bus_);
  base::test::TestFuture<const device::LocationProvider*,
                         device::mojom::GeopositionResultPtr>
      location_update_future;
  provider.SetUpdateCallback(location_update_future.GetRepeatingCallback());
  provider.OnPermissionGranted();

  provider.StartProvider(/*high_accuracy=*/true);
  RunOnOriginSequence(base::DoNothing());

  // The first session fails, but the provider restarts before the error is
  // delivered. SimulateCreateSessionFailure() would deliver it, so this runs
  // the callback directly; the origin is this sequence in this test.
  ASSERT_FALSE(create_session_callback_.is_null());
  std::move(create_session_callback_).Run(nullptr, nullptr);
  provider.StartProvider(/*high_accuracy=*/false);

  SimulateCreateSessionResponse("/org/freedesktop/portal/desktop/session/2");
  SimulateStartResponse("/org/freedesktop/portal/desktop/request/2");
  SimulateLocationUpdated("/org/freedesktop/portal/desktop/session/2", 37.7749,
                          -122.4194, 10.0);

  auto [prov, result] = location_update_future.Take();
  ASSERT_TRUE(result->is_position());
  EXPECT_DOUBLE_EQ(result->get_position()->latitude, 37.7749);
}

TEST_F(LocationProviderLinuxPortalTest,
       InitializationFailurePortalNotAvailable) {
  device::LocationProviderLinuxPortal provider(origin_task_runner_, mock_bus_);

  // Set up the portal state to Failed so that OnPortalRequested is called with
  // version 0.
  dbus_xdg::SetPortalStateForTesting(dbus_xdg::PortalRegistrarState::kFailed);

  base::test::TestFuture<const device::LocationProvider*,
                         device::mojom::GeopositionResultPtr>
      location_update_future;
  provider.SetUpdateCallback(location_update_future.GetRepeatingCallback());

  provider.StartProvider(/*high_accuracy=*/true);

  auto [prov, result] = location_update_future.Take();
  ASSERT_TRUE(result->is_error());
  EXPECT_EQ(result->get_error()->error_code,
            device::mojom::GeopositionErrorCode::kPositionUnavailable);
}

TEST_F(LocationProviderLinuxPortalTest, InitializationFailureCreateSession) {
  device::LocationProviderLinuxPortal provider(origin_task_runner_, mock_bus_);

  base::test::TestFuture<const device::LocationProvider*,
                         device::mojom::GeopositionResultPtr>
      location_update_future;
  provider.SetUpdateCallback(location_update_future.GetRepeatingCallback());

  provider.StartProvider(/*high_accuracy=*/true);

  // Simulate CreateSession error (passing null response).
  ASSERT_NO_FATAL_FAILURE(SimulateCreateSessionFailure());

  auto [prov, result] = location_update_future.Take();
  ASSERT_TRUE(result->is_error());
  EXPECT_EQ(result->get_error()->error_code,
            device::mojom::GeopositionErrorCode::kPositionUnavailable);
}

TEST_F(LocationProviderLinuxPortalTest,
       CreateSessionNotAllowedReportsPermissionDenied) {
  base::HistogramTester histogram_tester;
  device::LocationProviderLinuxPortal provider(origin_task_runner_, mock_bus_);

  base::test::TestFuture<const device::LocationProvider*,
                         device::mojom::GeopositionResultPtr>
      location_update_future;
  provider.SetUpdateCallback(location_update_future.GetRepeatingCallback());

  provider.StartProvider(/*high_accuracy=*/true);
  ASSERT_NO_FATAL_FAILURE(
      SimulateCreateSessionError("org.freedesktop.portal.Error.NotAllowed"));

  auto [prov, result] = location_update_future.Take();
  ASSERT_TRUE(result->is_error());
  EXPECT_EQ(result->get_error()->error_code,
            device::mojom::GeopositionErrorCode::kPermissionDenied);
  EXPECT_EQ(
      result->get_error()->error_message,
      device::GeolocationProviderImpl::kSystemPermissionDeniedErrorMessage);
  EXPECT_EQ(
      result->get_error()->error_technical,
      device::GeolocationProviderImpl::kSystemPermissionDeniedErrorTechnical);
  histogram_tester.ExpectUniqueSample(kErrorCodeHistogram,
                                      /*kCreateSessionNotAllowed*/ 2, 1);
}

// A signal connection failure after an OS-level denial must not replace the
// denial with an error that makes the manager fall back to the network.
TEST_F(LocationProviderLinuxPortalTest, KeepsFirstErrorOfSession) {
  base::HistogramTester histogram_tester;
  dbus::ObjectProxy::OnConnectedCallback signal_connected_callback;
  EXPECT_CALL(*mock_portal_proxy_,
              ConnectToSignal(kLocationInterface, "LocationUpdated", _, _))
      .WillOnce([&](const std::string&, const std::string&,
                    dbus::ObjectProxy::SignalCallback,
                    dbus::ObjectProxy::OnConnectedCallback callback) {
        signal_connected_callback = std::move(callback);
      });
  device::LocationProviderLinuxPortal provider(origin_task_runner_, mock_bus_);
  base::test::TestFuture<const device::LocationProvider*,
                         device::mojom::GeopositionResultPtr>
      location_update_future;
  provider.SetUpdateCallback(location_update_future.GetRepeatingCallback());

  provider.StartProvider(/*high_accuracy=*/true);
  ASSERT_NO_FATAL_FAILURE(
      SimulateCreateSessionError("org.freedesktop.portal.Error.NotAllowed"));
  auto [prov, result] = location_update_future.Take();
  EXPECT_EQ(result->get_error()->error_code,
            device::mojom::GeopositionErrorCode::kPermissionDenied);

  RunOnOriginSequence(base::BindLambdaForTesting([&] {
    ASSERT_FALSE(signal_connected_callback.is_null());
    std::move(signal_connected_callback)
        .Run(kLocationInterface, "LocationUpdated", false);
  }));
  EXPECT_FALSE(location_update_future.IsReady());
  histogram_tester.ExpectUniqueSample(kErrorCodeHistogram,
                                      /*kCreateSessionNotAllowed*/ 2, 1);
}

TEST_F(LocationProviderLinuxPortalTest,
       StartUserCancelledReportsPermissionDenied) {
  base::HistogramTester histogram_tester;
  device::LocationProviderLinuxPortal provider(origin_task_runner_, mock_bus_);

  base::test::TestFuture<const device::LocationProvider*,
                         device::mojom::GeopositionResultPtr>
      location_update_future;
  provider.SetUpdateCallback(location_update_future.GetRepeatingCallback());

  provider.StartProvider(/*high_accuracy=*/true);
  SimulateCreateSessionResponse("/org/freedesktop/portal/desktop/session/1");
  SimulateStartResponse("/org/freedesktop/portal/desktop/request/1");
  ASSERT_NO_FATAL_FAILURE(SimulateStartSignalResponse(1));

  auto [prov, result] = location_update_future.Take();
  ASSERT_TRUE(result->is_error());
  EXPECT_EQ(result->get_error()->error_code,
            device::mojom::GeopositionErrorCode::kPermissionDenied);
  EXPECT_EQ(
      result->get_error()->error_message,
      device::GeolocationProviderImpl::kSystemPermissionDeniedErrorMessage);
  EXPECT_EQ(
      result->get_error()->error_technical,
      device::GeolocationProviderImpl::kSystemPermissionDeniedErrorTechnical);
  histogram_tester.ExpectUniqueSample(kErrorCodeHistogram,
                                      /*kStartCancelledByUser*/ 8, 1);

  provider.StopProvider();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return histogram_tester.GetAllSamples(kSessionResultHistogram).size() == 1;
  }));
  histogram_tester.ExpectUniqueSample(kSessionResultHistogram,
                                      /*kPermissionDenied*/ 1, 1);
}

TEST_F(LocationProviderLinuxPortalTest,
       StartCancelledOtherReportsPositionUnavailable) {
  base::HistogramTester histogram_tester;
  device::LocationProviderLinuxPortal provider(origin_task_runner_, mock_bus_);

  base::test::TestFuture<const device::LocationProvider*,
                         device::mojom::GeopositionResultPtr>
      location_update_future;
  provider.SetUpdateCallback(location_update_future.GetRepeatingCallback());

  provider.StartProvider(/*high_accuracy=*/true);
  SimulateCreateSessionResponse("/org/freedesktop/portal/desktop/session/1");
  SimulateStartResponse("/org/freedesktop/portal/desktop/request/1");
  ASSERT_NO_FATAL_FAILURE(SimulateStartSignalResponse(2));

  auto [prov, result] = location_update_future.Take();
  ASSERT_TRUE(result->is_error());
  EXPECT_EQ(result->get_error()->error_code,
            device::mojom::GeopositionErrorCode::kPositionUnavailable);
  histogram_tester.ExpectUniqueSample(kErrorCodeHistogram,
                                      /*kStartCancelledOther*/ 9, 1);

  provider.StopProvider();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return histogram_tester.GetAllSamples(kSessionResultHistogram).size() == 1;
  }));
  histogram_tester.ExpectUniqueSample(kSessionResultHistogram,
                                      /*kPortalError*/ 2, 1);
}

TEST_F(LocationProviderLinuxPortalTest, DiagnosticsReflectState) {
  device::LocationProviderLinuxPortal provider(origin_task_runner_, mock_bus_);
  device::mojom::GeolocationDiagnostics diag;

  provider.FillDiagnostics(diag);
  EXPECT_EQ(diag.provider_state,
            device::mojom::GeolocationDiagnostics::ProviderState::kStopped);

  provider.StartProvider(/*high_accuracy=*/true);
  provider.FillDiagnostics(diag);
  EXPECT_EQ(
      diag.provider_state,
      device::mojom::GeolocationDiagnostics::ProviderState::kHighAccuracy);

  provider.StartProvider(/*high_accuracy=*/false);
  provider.FillDiagnostics(diag);
  EXPECT_EQ(diag.provider_state,
            device::mojom::GeolocationDiagnostics::ProviderState::kLowAccuracy);
}

TEST_F(LocationProviderLinuxPortalTest, StopProviderResetsState) {
  device::LocationProviderLinuxPortal provider(origin_task_runner_, mock_bus_);
  provider.StartProvider(/*high_accuracy=*/true);
  provider.StopProvider();

  device::mojom::GeolocationDiagnostics diag;
  provider.FillDiagnostics(diag);
  EXPECT_EQ(diag.provider_state,
            device::mojom::GeolocationDiagnostics::ProviderState::kStopped);
}

// Checks that StopProvider() drops a position that the client already posted
// back but that has not run yet.
TEST_F(LocationProviderLinuxPortalTest, StopProviderDropsInFlightPosition) {
  device::LocationProviderLinuxPortal provider(origin_task_runner_, mock_bus_);
  provider.SetUpdateCallback(base::BindLambdaForTesting(
      [](const device::LocationProvider*, device::mojom::GeopositionResultPtr) {
        ADD_FAILURE();
      }));
  provider.OnPermissionGranted();
  provider.StartProvider(/*high_accuracy=*/true);
  SimulateCreateSessionResponse("/org/freedesktop/portal/desktop/session/1");
  SimulateStartResponse("/org/freedesktop/portal/desktop/request/1");

  // The origin is this sequence in this test, so the position is posted back
  // but not yet delivered when the provider stops.
  EmitLocationUpdated("/org/freedesktop/portal/desktop/session/1", 37.7749,
                      -122.4194, 10.0);
  provider.StopProvider();
  RunOnOriginSequence(base::DoNothing());

  EXPECT_EQ(provider.GetPosition(), nullptr);
}

// Checks that StopProvider() drops an error that the client already posted back
// but that has not run yet.
TEST_F(LocationProviderLinuxPortalTest, StopProviderDropsInFlightError) {
  device::LocationProviderLinuxPortal provider(origin_task_runner_, mock_bus_);
  provider.SetUpdateCallback(base::BindLambdaForTesting(
      [](const device::LocationProvider*, device::mojom::GeopositionResultPtr) {
        ADD_FAILURE();
      }));
  provider.StartProvider(/*high_accuracy=*/true);
  RunOnOriginSequence(base::DoNothing());

  // SimulateCreateSessionFailure() would deliver the error, so this runs the
  // callback directly; the origin is this sequence in this test.
  ASSERT_FALSE(create_session_callback_.is_null());
  std::move(create_session_callback_).Run(nullptr, nullptr);
  provider.StopProvider();
  RunOnOriginSequence(base::DoNothing());

  EXPECT_EQ(provider.GetPosition(), nullptr);
}

// Checks that restarting the provider with a new accuracy while the portal
// request of the previous start is still pending drops that request, so only
// one session is created.
TEST_F(LocationProviderLinuxPortalTest, RestartCancelsPendingPortalRequest) {
  // With the registrar uninitialized, RequestXdgDesktopPortal() answers only
  // once the portal version query below is answered.
  dbus_xdg::SetPortalStateForTesting(dbus_xdg::PortalRegistrarState::kIdle);

  // Systemd is absent and the portal service is running.
  auto mock_dbus_proxy = base::MakeRefCounted<dbus::MockObjectProxy>(
      mock_bus_.get(), DBUS_SERVICE_DBUS, dbus::ObjectPath(DBUS_PATH_DBUS));
  ON_CALL(*mock_bus_,
          GetObjectProxy(DBUS_SERVICE_DBUS, dbus::ObjectPath(DBUS_PATH_DBUS)))
      .WillByDefault(Return(mock_dbus_proxy.get()));
  ON_CALL(*mock_dbus_proxy, CallMethod(_, _, _))
      .WillByDefault([](dbus::MethodCall* call, int timeout_ms,
                        dbus::ObjectProxy::ResponseCallback callback) {
        EXPECT_EQ(call->GetMember(), "NameHasOwner");
        dbus::MessageReader reader(call);
        std::string name;
        reader.PopString(&name);
        auto response = dbus::Response::CreateEmpty();
        dbus::MessageWriter writer(response.get());
        writer.AppendBool(name == kPortalServiceName);
        std::move(callback).Run(response.get());
      });

  dbus::ObjectProxy::ResponseCallback version_callback;
  ON_CALL(*mock_portal_proxy_, CallMethod(_, _, _))
      .WillByDefault([&](dbus::MethodCall* call, int timeout_ms,
                         dbus::ObjectProxy::ResponseCallback callback) {
        EXPECT_EQ(call->GetMember(), "Get");
        version_callback = std::move(callback);
      });

  device::LocationProviderLinuxPortal provider(origin_task_runner_, mock_bus_);
  provider.StartProvider(/*high_accuracy=*/false);
  provider.StartProvider(/*high_accuracy=*/true);
  RunOnOriginSequence(base::DoNothing());
  ASSERT_FALSE(version_callback.is_null());
  EXPECT_EQ(create_session_count_, 0);

  // This answers the requests of both starts.
  RunOnOriginSequence(base::BindLambdaForTesting([&] {
    auto response = dbus::Response::CreateEmpty();
    dbus::MessageWriter writer(response.get());
    writer.AppendVariantOfUint32(1);
    std::move(version_callback).Run(response.get());
  }));

  EXPECT_EQ(create_session_count_, 1);
}

// Regression test for crbug.com/583913693: in the browser the shared session
// bus belongs to the UI thread, and StartProvider() runs on the Geolocation
// thread. Calling the bus from StartProvider() crashed on the
// `dbus::Bus::AssertOnOriginThread()` CHECK in RequestXdgDesktopPortal().
TEST_F(LocationProviderLinuxPortalTest, UsesBusOnItsOriginSequence) {
  // The fixture's bus mocks fail the test if they run on any other sequence.
  origin_task_runner_ = base::ThreadPool::CreateSequencedTaskRunner({});
  EXPECT_CALL(*mock_bus_, AssertOnOriginThread()).Times(AtLeast(1));

  device::LocationProviderLinuxPortal provider(origin_task_runner_, mock_bus_);
  base::test::TestFuture<const device::LocationProvider*,
                         device::mojom::GeopositionResultPtr>
      location_update_future;
  provider.SetUpdateCallback(location_update_future.GetRepeatingCallback());
  provider.OnPermissionGranted();
  provider.StartProvider(/*high_accuracy=*/true);

  SimulateCreateSessionResponse("/org/freedesktop/portal/desktop/session/1");
  SimulateStartResponse("/org/freedesktop/portal/desktop/request/1");
  SimulateLocationUpdated("/org/freedesktop/portal/desktop/session/1", 37.7749,
                          -122.4194, 10.0);

  auto [prov, result] = location_update_future.Take();
  ASSERT_TRUE(result->is_position());
  EXPECT_DOUBLE_EQ(result->get_position()->latitude, 37.7749);
}

}  // namespace
