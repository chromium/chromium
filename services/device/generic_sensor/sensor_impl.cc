// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/device/generic_sensor/sensor_impl.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "services/device/generic_sensor/sensor_provider_impl.h"
#include "services/device/public/cpp/device_features.h"

namespace device {

namespace {

// Allow a 10% jitter margin below the requested sampling interval so hardware
// readings arriving slightly early are not dropped.
constexpr double kPollingIntervalJitterMargin = 0.9;

}  // namespace

// Receives suspend/resume control messages from the browser process via Mojo
// and forwards them to the associated SensorImpl. This allows the browser
// to supervise the sensor session (e.g. suspending it when the page is
// backgrounded or in BFCache).
class SensorImpl::SensorClientControllerImpl
    : public mojom::SensorClientController {
 public:
  SensorClientControllerImpl(
      SensorImpl* sensor,
      mojo::PendingReceiver<mojom::SensorClientController> receiver)
      : sensor_(sensor), receiver_(this, std::move(receiver)) {
    // A disconnect on the control pipe indicates that the browser/controller is
    // revoking access to the sensor (e.g., when the user revokes sensor
    // permissions in site settings while active, or when the frame is
    // destroyed). Removing the sensor tears down the renderer-facing Sensor and
    // SensorClient pipes.
    receiver_.set_disconnect_handler(base::BindOnce(
        &SensorClientControllerImpl::OnDisconnect, base::Unretained(this)));
  }
  void Suspend() override { sensor_->OnControllerSuspend(); }
  void Resume() override { sensor_->OnControllerResume(); }

 private:
  void OnDisconnect() { sensor_->OnControllerDisconnect(); }
  raw_ptr<SensorImpl> sensor_;
  mojo::Receiver<mojom::SensorClientController> receiver_;
};

SensorImpl::SensorImpl(
    scoped_refptr<PlatformSensor> sensor,
    mojo::PendingReceiver<mojom::SensorClientController> controller,
    bool initially_suspended,
    SensorProviderImpl* provider)
    : sensor_(std::move(sensor)),
      reading_notification_enabled_(true),
      client_suspended_(false),
      controller_suspended_(initially_suspended),
      provider_(provider) {
  sensor_->AddClient(this);
  if (controller.is_valid()) {
    client_controller_ = std::make_unique<SensorClientControllerImpl>(
        this, std::move(controller));
  }
}

SensorImpl::~SensorImpl() {
  sensor_->RemoveClient(this);
}

mojo::PendingReceiver<mojom::SensorClient> SensorImpl::GetClient() {
  return client_.BindNewPipeAndPassReceiver();
}

void SensorImpl::AddConfiguration(
    const PlatformSensorConfiguration& configuration,
    AddConfigurationCallback callback) {
  if (!std::isfinite(configuration.frequency())) {
    std::move(callback).Run(false);
    return;
  }
  // TODO(Mikhail): To avoid overflowing browser by repeated AddConfigs
  // (maybe limit the number of configs per client).
  bool started = sensor_->StartListening(this, configuration);
  if (started) {
    active_frequencies_.push_back(configuration.frequency());
  }
  std::move(callback).Run(started);
  if (started) {
    MaybeSendInitialReading();
  }
}

void SensorImpl::GetDefaultConfiguration(
    GetDefaultConfigurationCallback callback) {
  std::move(callback).Run(sensor_->GetDefaultConfiguration());
}

void SensorImpl::RemoveConfiguration(
    const PlatformSensorConfiguration& configuration) {
  sensor_->StopListening(this, configuration);
  auto frequency_it =
      std::ranges::find(active_frequencies_, configuration.frequency());
  if (frequency_it != active_frequencies_.end()) {
    active_frequencies_.erase(frequency_it);
  }
  if (active_frequencies_.empty()) {
    if (sensor_->GetReportingMode() == mojom::ReportingMode::ON_CHANGE) {
      last_sent_timestamp_.reset();
    } else {
      needs_resumed_reading_ = true;
    }
  }
}

void SensorImpl::Suspend() {
  if (client_suspended_) {
    return;
  }
  client_suspended_ = true;
  if (sensor_->GetReportingMode() == mojom::ReportingMode::ON_CHANGE) {
    last_sent_timestamp_.reset();
  } else {
    needs_resumed_reading_ = true;
  }
  sensor_->UpdateSensor();
}

void SensorImpl::Resume() {
  if (!client_suspended_) {
    return;
  }
  client_suspended_ = false;
  sensor_->UpdateSensor();
  MaybeSendInitialReading();
}

void SensorImpl::OnControllerSuspend() {
  if (controller_suspended_) {
    return;
  }
  controller_suspended_ = true;
  if (IsSuspended()) {
    if (sensor_->GetReportingMode() == mojom::ReportingMode::ON_CHANGE) {
      last_sent_timestamp_.reset();
    } else {
      needs_resumed_reading_ = true;
    }
  }
  sensor_->UpdateSensor();
}

void SensorImpl::OnControllerResume() {
  if (!controller_suspended_) {
    return;
  }
  controller_suspended_ = false;
  sensor_->UpdateSensor();
  MaybeSendInitialReading();
}

void SensorImpl::OnControllerDisconnect() {
  provider_->RemoveSensor(this);
}

void SensorImpl::ConfigureReadingChangeNotifications(bool enabled) {
  reading_notification_enabled_ = enabled;
}

void SensorImpl::OnSensorReadingChanged(mojom::SensorType type) {
  DCHECK(!IsSuspended());
  if (client_ && reading_notification_enabled_ &&
      sensor_->GetReportingMode() == mojom::ReportingMode::ON_CHANGE) {
    client_->SensorReadingChanged(SensorReading());
  }
}

void SensorImpl::OnSensorReadingUpdated(const SensorReading& reading,
                                        mojom::SensorType type) {
  DCHECK(!IsSuspended());
  if (!client_.is_connected() || !std::isfinite(reading.timestamp())) {
    return;
  }

  base::TimeDelta current_timestamp = base::Seconds(reading.timestamp());
  if (current_timestamp.is_inf()) {
    return;
  }

  if (sensor_->GetReportingMode() == mojom::ReportingMode::ON_CHANGE) {
    if (!reading_notification_enabled_ || active_frequencies_.empty()) {
      return;
    }
    if (last_sent_timestamp_.has_value() &&
        current_timestamp <= *last_sent_timestamp_) {
      return;
    }
    last_sent_timestamp_ = current_timestamp;
    client_->SensorReadingChanged(reading);
  } else {
    std::optional<double> max_frequency = GetMaximumRequestedFrequency();
    if (!max_frequency.has_value() || *max_frequency <= 0.0) {
      return;
    }
    base::TimeDelta interval =
        base::Seconds((1.0 / *max_frequency) * kPollingIntervalJitterMargin);
    const bool allow_resumed_reading =
        needs_resumed_reading_ && last_sent_timestamp_.has_value() &&
        (sensor_->IsVirtual() ? current_timestamp >= *last_sent_timestamp_
                              : current_timestamp == *last_sent_timestamp_);
    if (!last_sent_timestamp_.has_value() ||
        current_timestamp - *last_sent_timestamp_ >= interval ||
        allow_resumed_reading) {
      needs_resumed_reading_ = false;
      last_sent_timestamp_ = current_timestamp;
      client_->SensorReadingChanged(reading);
    }
  }
}

void SensorImpl::OnSensorError() {
  if (client_)
    client_->RaiseError();
}

bool SensorImpl::IsSuspended() {
  if (sensor_->IsVirtual()) {
    return client_suspended_;
  }
  return client_suspended_ || controller_suspended_;
}

std::optional<double> SensorImpl::GetMaximumRequestedFrequency() const {
  if (active_frequencies_.empty()) {
    return std::nullopt;
  }
  return *std::ranges::max_element(active_frequencies_);
}

void SensorImpl::MaybeSendInitialReading() {
  if (!base::FeatureList::IsEnabled(features::kSensorsOverMojo) ||
      IsSuspended()) {
    return;
  }
  SensorReading reading;
  if (sensor_->GetLatestRoundedReading(&reading)) {
    OnSensorReadingUpdated(reading, sensor_->GetType());
  }
}

}  // namespace device
