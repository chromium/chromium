// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_DEVICE_GEOLOCATION_LOCATION_PROVIDER_LINUX_PORTAL_H_
#define SERVICES_DEVICE_GEOLOCATION_LOCATION_PROVIDER_LINUX_PORTAL_H_

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/threading/sequence_bound.h"
#include "services/device/public/cpp/geolocation/location_provider.h"
#include "services/device/public/mojom/geoposition.mojom.h"

namespace dbus {
class Bus;
}  // namespace dbus

namespace device {

// LocationProvider implementation for Linux desktops using XDG Desktop Portal
// (org.freedesktop.portal.Location).
//
// The provider runs on the geolocation sequence, while the D-Bus bus may only
// be used on its origin sequence. All D-Bus work is therefore delegated to a
// `PortalClient` that lives on `bus_task_runner`, which must be the origin
// sequence of `bus`, or the thread that owns the shared session bus when `bus`
// is null.
class LocationProviderLinuxPortal : public LocationProvider {
 public:
  explicit LocationProviderLinuxPortal(
      scoped_refptr<base::SequencedTaskRunner> bus_task_runner,
      scoped_refptr<dbus::Bus> bus = nullptr);
  LocationProviderLinuxPortal(const LocationProviderLinuxPortal&) = delete;
  LocationProviderLinuxPortal& operator=(const LocationProviderLinuxPortal&) =
      delete;
  ~LocationProviderLinuxPortal() override;

  // LocationProvider implementation:
  void FillDiagnostics(mojom::GeolocationDiagnostics& diagnostics) override;
  void SetUpdateCallback(
      const LocationProviderUpdateCallback& callback) override;
  void StartProvider(bool high_accuracy) override;
  void StopProvider() override;
  const mojom::GeopositionResult* GetPosition() override;
  void OnPermissionGranted() override;

 private:
  class PortalClient;

  void OnPortalPosition(mojom::GeopositionPtr position);
  void OnPortalError(mojom::GeopositionErrorPtr error);

  base::SequenceBound<PortalClient> client_;
  bool is_started_ = false;
  bool high_accuracy_ = false;
  bool permission_granted_ = false;
  LocationProviderUpdateCallback callback_;
  mojom::GeopositionResultPtr last_result_;

  base::WeakPtrFactory<LocationProviderLinuxPortal> weak_ptr_factory_{this};
};

std::unique_ptr<LocationProvider> NewSystemLocationProvider(
    scoped_refptr<base::SequencedTaskRunner> main_task_runner);

}  // namespace device

#endif  // SERVICES_DEVICE_GEOLOCATION_LOCATION_PROVIDER_LINUX_PORTAL_H_
