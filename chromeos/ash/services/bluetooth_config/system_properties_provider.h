// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_SERVICES_BLUETOOTH_CONFIG_SYSTEM_PROPERTIES_PROVIDER_H_
#define CHROMEOS_ASH_SERVICES_BLUETOOTH_CONFIG_SYSTEM_PROPERTIES_PROVIDER_H_

#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "chromeos/ash/services/bluetooth_config/public/mojom/cros_bluetooth_config.mojom.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote_set.h"

namespace ash::bluetooth_config {

// Provides system Bluetooth properties, including Bluetooth availability and
// on/off state.
class SystemPropertiesProvider {
 public:
  class Observer : public base::CheckedObserver {
   public:
    ~Observer() override;

    // Invoked whenever system properties change.
    virtual void OnPropertiesUpdated() = 0;
  };

  virtual ~SystemPropertiesProvider();

  // Adds an observer of system properties. |observer| will be notified of
  // the current properties immediately as a result of this function, then again
  // each time system properties change. To stop observing, clients should
  // disconnect the Mojo pipe to |observer| by deleting the associated Receiver.
  void Observe(mojo::PendingRemote<mojom::SystemPropertiesObserver> observer);

  // Returns whether Bluetooth settings can be modified in the current session.
  bool CanModifyBluetooth() const;

  // Adds or removes an in-process observer of system property changes.
  // `observer` must be non-null and must be removed before `this` is destroyed.
  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

 protected:
  SystemPropertiesProvider();

  virtual mojom::BluetoothSystemState ComputeSystemState() const = 0;
  virtual mojom::BluetoothModificationState ComputeModificationState()
      const = 0;
  virtual std::vector<mojom::PairedBluetoothDevicePropertiesPtr>
  GetPairedDevices() const = 0;

  // Notifies all observers of property changes; should be called by derived
  // types to notify observers of property changes.
  void NotifyPropertiesChanged();

 private:
  friend class SystemPropertiesProviderImplTest;

  mojom::BluetoothSystemPropertiesPtr GenerateProperties();

  // Flushes queued Mojo messages in unit tests.
  void FlushForTesting();

  void NotifyObserver(mojom::SystemPropertiesObserver* observer,
                      mojom::BluetoothSystemPropertiesPtr properties);

  mojo::RemoteSet<mojom::SystemPropertiesObserver> observers_;
  base::ObserverList<Observer> local_observers_;
};

}  // namespace ash::bluetooth_config

#endif  // CHROMEOS_ASH_SERVICES_BLUETOOTH_CONFIG_SYSTEM_PROPERTIES_PROVIDER_H_
