// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/device/geolocation/location_provider_linux_portal.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/dbus/thread_linux/dbus_thread_linux.h"
#include "components/dbus/utils/call_method.h"
#include "components/dbus/utils/connect_to_signal.h"
#include "components/dbus/utils/variant.h"
#include "components/dbus/xdg/portal.h"
#include "components/dbus/xdg/request.h"
#include "components/dbus/xdg/session.h"
#include "dbus/bus.h"
#include "dbus/message.h"
#include "dbus/object_path.h"
#include "dbus/object_proxy.h"
#include "services/device/geolocation/geolocation_provider_impl.h"
#include "services/device/public/cpp/geolocation/geoposition.h"

namespace device {

namespace {

constexpr char kPortalServiceName[] = "org.freedesktop.portal.Desktop";
constexpr char kPortalObjectPath[] = "/org/freedesktop/portal/desktop";
constexpr char kLocationInterface[] = "org.freedesktop.portal.Location";

constexpr char kStartMethod[] = "Start";

constexpr char kLocationUpdatedSignal[] = "LocationUpdated";

// Location accuracy values matching org.freedesktop.portal.Location spec.
enum class LocationAccuracy : uint32_t {
  kNone = 0,
  kCountry = 1,
  kCity = 2,
  kNeighborhood = 3,
  kStreet = 4,
  kExact = 5,
};

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(LinuxPortalLocationSessionResult)
enum class SessionResult {
  kSuccess = 0,
  kPermissionDenied = 1,
  kPortalError = 2,
  kMaxValue = kPortalError,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/geolocation/enums.xml:LinuxPortalLocationSessionResult)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(LinuxPortalLocationErrorCode)
enum class ErrorCode {
  kPortalUnavailable = 0,
  kSignalConnectionFailed = 1,
  kCreateSessionNotAllowed = 2,
  kCreateSessionFailed = 3,
  kStartSignalConnectionFailed = 4,
  kStartMethodCallFailed = 5,
  kStartInvalidMethodResponse = 6,
  kStartInvalidSignalResponse = 7,
  kStartCancelledByUser = 8,
  kStartCancelledOther = 9,
  kStartInvalidResponseCode = 10,
  kMaxValue = kStartInvalidResponseCode,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/geolocation/enums.xml:LinuxPortalLocationErrorCode)

ErrorCode StartErrorToErrorCode(dbus_xdg::ResponseError error) {
  switch (error) {
    case dbus_xdg::ResponseError::kSignalConnectionFailed:
      return ErrorCode::kStartSignalConnectionFailed;
    case dbus_xdg::ResponseError::kMethodCallFailed:
      return ErrorCode::kStartMethodCallFailed;
    case dbus_xdg::ResponseError::kInvalidMethodResponse:
      return ErrorCode::kStartInvalidMethodResponse;
    case dbus_xdg::ResponseError::kInvalidSignalResponse:
      return ErrorCode::kStartInvalidSignalResponse;
    case dbus_xdg::ResponseError::kRequestCancelledByUser:
      return ErrorCode::kStartCancelledByUser;
    case dbus_xdg::ResponseError::kRequestCancelledOther:
      return ErrorCode::kStartCancelledOther;
    case dbus_xdg::ResponseError::kInvalidResponseCode:
      return ErrorCode::kStartInvalidResponseCode;
  }
}

}  // namespace

// Owns the portal session. Lives on the bus origin sequence and reports
// positions through `position_callback_` and errors through `error_callback_`.
class LocationProviderLinuxPortal::PortalClient {
 public:
  using PositionCallback = base::RepeatingCallback<void(mojom::GeopositionPtr)>;
  using ErrorCallback =
      base::RepeatingCallback<void(mojom::GeopositionErrorPtr)>;

  explicit PortalClient(scoped_refptr<dbus::Bus> bus)
      : bus_(bus ? std::move(bus) : dbus_thread_linux::GetSharedSessionBus()) {}
  PortalClient(const PortalClient&) = delete;
  PortalClient& operator=(const PortalClient&) = delete;
  ~PortalClient() { Stop(); }

  void Start(bool high_accuracy,
             PositionCallback position_callback,
             ErrorCallback error_callback);
  void Stop();

 private:
  void OnPortalRequested(uint32_t portal_version);
  void OnCreateSessionResponse(dbus_xdg::Session* session);
  void OnStartResponse(dbus_xdg::Results results);
  void OnLocationUpdated(dbus_utils::ConnectToSignalResultSig<"oa{sv}"> result);
  void OnSignalConnected(const std::string& interface_name,
                         const std::string& signal_name,
                         bool connected);
  void ReportError(ErrorCode error);

  scoped_refptr<dbus::Bus> bus_;
  PositionCallback position_callback_;
  ErrorCallback error_callback_;
  raw_ptr<dbus::ObjectProxy> portal_proxy_ = nullptr;
  std::unique_ptr<dbus_xdg::Session> session_;
  std::unique_ptr<dbus_xdg::Request> start_request_;
  bool is_signal_connected_ = false;
  bool is_started_ = false;
  bool high_accuracy_ = false;
  std::optional<SessionResult> session_result_;
  bool position_received_ = false;

  base::WeakPtrFactory<PortalClient> weak_ptr_factory_{this};
  base::WeakPtrFactory<PortalClient> session_weak_ptr_factory_{this};
};

void LocationProviderLinuxPortal::PortalClient::Start(
    bool high_accuracy,
    PositionCallback position_callback,
    ErrorCallback error_callback) {
  position_callback_ = std::move(position_callback);
  error_callback_ = std::move(error_callback);

  if (is_started_) {
    if (high_accuracy_ == high_accuracy) {
      return;
    }
    Stop();
  }

  is_started_ = true;
  high_accuracy_ = high_accuracy;

  dbus_xdg::RequestXdgDesktopPortal(
      bus_.get(), kLocationInterface,
      base::BindOnce(&PortalClient::OnPortalRequested,
                     session_weak_ptr_factory_.GetWeakPtr()));
}

void LocationProviderLinuxPortal::PortalClient::Stop() {
  if (!is_started_) {
    return;
  }

  is_started_ = false;
  session_weak_ptr_factory_.InvalidateWeakPtrs();

  // Like `Geolocation.CoreLocationProvider.SessionResult`, skip sessions that
  // stopped before reporting a position or an error.
  if (session_result_ || position_received_) {
    base::UmaHistogramEnumeration(
        "Geolocation.LocationProviderLinuxPortal.SessionResult",
        session_result_.value_or(SessionResult::kSuccess));
  }
  session_result_.reset();
  position_received_ = false;

  start_request_.reset();
  session_.reset();
  portal_proxy_ = nullptr;
}

void LocationProviderLinuxPortal::PortalClient::OnPortalRequested(
    uint32_t portal_version) {
  if (!is_started_) {
    return;
  }

  if (portal_version == 0) {
    ReportError(ErrorCode::kPortalUnavailable);
    return;
  }

  portal_proxy_ = bus_->GetObjectProxy(kPortalServiceName,
                                       dbus::ObjectPath(kPortalObjectPath));

  if (!is_signal_connected_) {
    is_signal_connected_ = true;
    dbus_utils::ConnectToSignal<"oa{sv}">(
        portal_proxy_, kLocationInterface, kLocationUpdatedSignal,
        base::BindRepeating(&PortalClient::OnLocationUpdated,
                            weak_ptr_factory_.GetWeakPtr()),
        base::BindOnce(&PortalClient::OnSignalConnected,
                       weak_ptr_factory_.GetWeakPtr()));
  }

  dbus_xdg::Dictionary options;
  options["accuracy"] = dbus_utils::Variant::Wrap<"u">(static_cast<uint32_t>(
      high_accuracy_ ? LocationAccuracy::kExact : LocationAccuracy::kCity));

  session_ = dbus_xdg::Session::CreateDirect(
      bus_, portal_proxy_, kLocationInterface, std::move(options),
      base::BindOnce(&PortalClient::OnCreateSessionResponse,
                     session_weak_ptr_factory_.GetWeakPtr()));
}

void LocationProviderLinuxPortal::PortalClient::OnCreateSessionResponse(
    dbus_xdg::Session* session) {
  if (!is_started_) {
    return;
  }

  if (!session) {
    DLOG(WARNING) << "Failed to create location portal session";
    const ErrorCode error =
        session_ && session_->error_name() ==
                        "org.freedesktop.portal.Error.NotAllowed"
            ? ErrorCode::kCreateSessionNotAllowed
            : ErrorCode::kCreateSessionFailed;
    session_.reset();
    ReportError(error);
    return;
  }

  start_request_ = std::make_unique<dbus_xdg::Request>(
      bus_, portal_proxy_, kLocationInterface, kStartMethod,
      dbus_xdg::Dictionary(),
      base::BindOnce(&PortalClient::OnStartResponse,
                     session_weak_ptr_factory_.GetWeakPtr()),
      session->path(), std::string(""));
}

void LocationProviderLinuxPortal::PortalClient::OnStartResponse(
    dbus_xdg::Results results) {
  if (!is_started_) {
    return;
  }

  if (!results.has_value()) {
    DLOG(WARNING) << "Failed to start location portal session";
    // `Request` allows being destroyed from its callback.
    start_request_.reset();
    session_.reset();
    ReportError(StartErrorToErrorCode(results.error()));
  }
}

void LocationProviderLinuxPortal::PortalClient::OnLocationUpdated(
    dbus_utils::ConnectToSignalResultSig<"oa{sv}"> result) {
  if (!is_started_ || !result.has_value()) {
    return;
  }

  auto [session_path, location_dict] = std::move(*result);
  if (!session_ || session_path != session_->path()) {
    return;
  }

  mojom::Geoposition position;
  position.timestamp = base::Time::Now();

  auto get_double_field = [&](const char* key, double& field) {
    if (auto it = location_dict.find(key); it != location_dict.end()) {
      if (auto val = std::move(it->second).Take<double>(); val.has_value()) {
        field = *val;
      }
    }
  };

  get_double_field("Latitude", position.latitude);
  get_double_field("Longitude", position.longitude);
  get_double_field("Altitude", position.altitude);
  get_double_field("Accuracy", position.accuracy);
  get_double_field("Speed", position.speed);
  get_double_field("Heading", position.heading);

  if (!ValidateGeoposition(position)) {
    return;
  }

  position_received_ = true;
  position_callback_.Run(position.Clone());
}

void LocationProviderLinuxPortal::PortalClient::OnSignalConnected(
    const std::string& interface_name,
    const std::string& signal_name,
    bool connected) {
  is_signal_connected_ = connected;
  if (!is_started_) {
    return;
  }

  if (!connected) {
    DLOG(ERROR) << "Failed to connect to " << interface_name << " for signal "
                << signal_name;
    ReportError(ErrorCode::kSignalConnectionFailed);
  }
}

void LocationProviderLinuxPortal::PortalClient::ReportError(ErrorCode error) {
  // Session creation and signal connection run concurrently, so both can fail
  // in one session. Keep the first error so that a later failure can't turn an
  // OS-level denial into a network fallback.
  if (session_result_) {
    return;
  }
  base::UmaHistogramEnumeration(
      "Geolocation.LocationProviderLinuxPortal.ErrorCode", error);
  // An OS-level denial is reported as `kPermissionDenied` so that
  // `LocationProviderManager` doesn't fall back to the network provider.
  if (error == ErrorCode::kCreateSessionNotAllowed ||
      error == ErrorCode::kStartCancelledByUser) {
    session_result_ = SessionResult::kPermissionDenied;
    error_callback_.Run(mojom::GeopositionError::New(
        mojom::GeopositionErrorCode::kPermissionDenied,
        GeolocationProviderImpl::kSystemPermissionDeniedErrorMessage,
        GeolocationProviderImpl::kSystemPermissionDeniedErrorTechnical));
    return;
  }
  session_result_ = SessionResult::kPortalError;
  error_callback_.Run(mojom::GeopositionError::New(
      mojom::GeopositionErrorCode::kPositionUnavailable, "", ""));
}

LocationProviderLinuxPortal::LocationProviderLinuxPortal(
    scoped_refptr<base::SequencedTaskRunner> bus_task_runner,
    scoped_refptr<dbus::Bus> bus) {
  client_.emplace(std::move(bus_task_runner), std::move(bus));
}

LocationProviderLinuxPortal::~LocationProviderLinuxPortal() = default;

void LocationProviderLinuxPortal::FillDiagnostics(
    mojom::GeolocationDiagnostics& diagnostics) {
  if (!is_started_) {
    diagnostics.provider_state =
        mojom::GeolocationDiagnostics::ProviderState::kStopped;
  } else if (high_accuracy_) {
    diagnostics.provider_state =
        mojom::GeolocationDiagnostics::ProviderState::kHighAccuracy;
  } else {
    diagnostics.provider_state =
        mojom::GeolocationDiagnostics::ProviderState::kLowAccuracy;
  }
}

void LocationProviderLinuxPortal::SetUpdateCallback(
    const LocationProviderUpdateCallback& callback) {
  callback_ = callback;
}

void LocationProviderLinuxPortal::StartProvider(bool high_accuracy) {
  if (is_started_ && high_accuracy_ == high_accuracy) {
    return;
  }

  is_started_ = true;
  high_accuracy_ = high_accuracy;
  // Drops results that the previous session already posted back.
  weak_ptr_factory_.InvalidateWeakPtrs();
  client_.AsyncCall(&PortalClient::Start)
      .WithArgs(high_accuracy,
                base::BindPostTaskToCurrentDefault(base::BindRepeating(
                    &LocationProviderLinuxPortal::OnPortalPosition,
                    weak_ptr_factory_.GetWeakPtr())),
                base::BindPostTaskToCurrentDefault(base::BindRepeating(
                    &LocationProviderLinuxPortal::OnPortalError,
                    weak_ptr_factory_.GetWeakPtr())));
}

void LocationProviderLinuxPortal::StopProvider() {
  if (!is_started_) {
    return;
  }

  is_started_ = false;
  weak_ptr_factory_.InvalidateWeakPtrs();
  client_.AsyncCall(&PortalClient::Stop);
}

const mojom::GeopositionResult* LocationProviderLinuxPortal::GetPosition() {
  return last_result_.get();
}

void LocationProviderLinuxPortal::OnPermissionGranted() {
  permission_granted_ = true;
  if (last_result_ && callback_) {
    callback_.Run(this, last_result_.Clone());
  }
}

void LocationProviderLinuxPortal::OnPortalPosition(
    mojom::GeopositionPtr position) {
  last_result_ = mojom::GeopositionResult::NewPosition(std::move(position));
  if (permission_granted_ && callback_) {
    callback_.Run(this, last_result_.Clone());
  }
}

void LocationProviderLinuxPortal::OnPortalError(
    mojom::GeopositionErrorPtr error) {
  last_result_ = mojom::GeopositionResult::NewError(std::move(error));
  if (callback_) {
    callback_.Run(this, last_result_.Clone());
  }
}

std::unique_ptr<LocationProvider> NewSystemLocationProvider(
    scoped_refptr<base::SequencedTaskRunner> main_task_runner) {
  return std::make_unique<LocationProviderLinuxPortal>(
      std::move(main_task_runner));
}

}  // namespace device
