// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_LOGIN_OOBE_CONFIGURATION_H_
#define CHROME_BROWSER_ASH_LOGIN_OOBE_CONFIGURATION_H_

#include <memory>
#include <string>

#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"

namespace ash {

// Configuration that might be used to automate passing through
// OOBE/enrollment screens
class OobeConfiguration {
 public:
  // Maximum time to wait for `org.chromium.OobeConfigRestore` to register on
  // D-Bus before falling back to an empty configuration. Bounded because
  // `dbus::ObjectProxy::WaitForServiceToBeAvailable` has no built-in timeout
  // and OOBE blocks wizard startup until `CheckCompleted()`. Already-registered
  // devices skip this wait when `is_device_registered` is true, while the
  // timeout still guards against a crashed or unresponsive daemon.
  static constexpr base::TimeDelta kWaitForServiceTimeout = base::Seconds(15);

  class Observer {
   public:
    Observer() = default;
    virtual ~Observer() = default;

    virtual void OnOobeConfigurationChanged() = 0;
  };

  OobeConfiguration();
  virtual ~OobeConfiguration();

  const base::DictValue& configuration() const { return configuration_; }

  bool CheckCompleted() const;

  void AddAndFireObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  void ResetConfiguration();

  // Starts an asynchronous check for OOBE configuration by waiting for
  // `org.chromium.OobeConfigRestore` on D-Bus (bounded by
  // `kWaitForServiceTimeout`) and fetching the configuration once available.
  // When `is_device_registered` is true, completes synchronously with an empty
  // configuration without waiting for D-Bus.
  //
  // Callers can observe completion via `AddAndFireObserver()` (which invokes
  // `Observer::OnOobeConfigurationChanged()` once finished, or immediately if
  // already completed) or poll `CheckCompleted()`.
  //
  // If called while a previous check is still in flight, cancels the pending
  // timeout timer and invalidates in-flight callbacks, replacing them with the
  // new check so observers are only notified for the latest request.
  void CheckConfiguration(bool is_device_registered);

  // Returns current OobeConfiguration instance and NULL if it hasn't been
  // initialized yet.
  static OobeConfiguration* Get();

  static void set_skip_check_for_testing(bool value) {
    skip_check_for_testing_ = value;
  }

 private:
  void OnServiceAvailable(bool service_is_available);
  void OnServiceWaitTimeout();
  void OnConfigurationCheck(bool has_configuration,
                            const std::string& configuration);
  void NotifyObservers();

  void UpdateConfigurationValues();

  // Pointer to the existing OobeConfiguration instance (if any).
  // Set in ctor, reset in dtor. Not owned since we need to control the lifetime
  // externally.
  // Instance is owned by ChromeSessionManager
  static OobeConfiguration* instance;

  // Some tests might require setting some expectations before configuration is
  // loaded. This field allows tests to skip actual configuration check in
  // CheckConfiguration() call. Once all expectations are set, test should set
  // this flag back to false and run CheckConfiguration() to proceed.
  static bool skip_check_for_testing_;

  // Tracks if configuration check is completed.
  bool check_completed_;

  // Dictionary value with configuration.
  base::DictValue configuration_;

  // Observers
  base::ObserverList<Observer>::Unchecked observer_list_;

  // Bounds waiting for `org.chromium.OobeConfigRestore` on D-Bus.
  base::OneShotTimer service_wait_timer_;

  // Factory of callbacks.
  base::WeakPtrFactory<OobeConfiguration> weak_factory_{this};
};

}  // namespace ash

#endif  // CHROME_BROWSER_ASH_LOGIN_OOBE_CONFIGURATION_H_
