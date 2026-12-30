// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/services/bluetooth_config/system_properties_provider.h"

#include "base/trace_event/trace_event.h"

namespace ash::bluetooth_config {

SystemPropertiesProvider::Observer::~Observer() = default;

SystemPropertiesProvider::SystemPropertiesProvider() = default;

SystemPropertiesProvider::~SystemPropertiesProvider() = default;

void SystemPropertiesProvider::Observe(
    mojo::PendingRemote<mojom::SystemPropertiesObserver> observer) {
  mojo::RemoteSetElementId id = observers_.Add(std::move(observer));
  NotifyObserver(observers_.Get(id), GenerateProperties());
}

bool SystemPropertiesProvider::CanModifyBluetooth() const {
  return ComputeModificationState() ==
         mojom::BluetoothModificationState::kCanModifyBluetooth;
}

void SystemPropertiesProvider::AddObserver(Observer* observer) {
  local_observers_.AddObserver(observer);
}

void SystemPropertiesProvider::RemoveObserver(Observer* observer) {
  local_observers_.RemoveObserver(observer);
}

void SystemPropertiesProvider::NotifyPropertiesChanged() {
  TRACE_EVENT0("ui", "SystemPropertiesProvider::NotifyPropertiesChanged");
  for (auto& observer : local_observers_) {
    observer.OnPropertiesUpdated();
  }

  mojom::BluetoothSystemPropertiesPtr properties = GenerateProperties();

  for (auto& observer : observers_)
    NotifyObserver(observer.get(), properties.Clone());
}

mojom::BluetoothSystemPropertiesPtr
SystemPropertiesProvider::GenerateProperties() {
  auto properties = mojom::BluetoothSystemProperties::New();
  properties->system_state = ComputeSystemState();
  properties->modification_state = ComputeModificationState();
  properties->paired_devices = GetPairedDevices();
  return properties;
}

void SystemPropertiesProvider::FlushForTesting() {
  observers_.FlushForTesting();  // IN-TEST
}

void SystemPropertiesProvider::NotifyObserver(
    mojom::SystemPropertiesObserver* observer,
    mojom::BluetoothSystemPropertiesPtr properties) {
  observer->OnPropertiesUpdated(std::move(properties));
}

}  // namespace ash::bluetooth_config
