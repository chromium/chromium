// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/oobe_configuration.h"

#include <optional>
#include <string_view>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/json/json_reader.h"
#include "base/location.h"
#include "base/logging.h"
#include "chrome/browser/ash/login/configuration_keys.h"
#include "chromeos/ash/components/dbus/oobe_config/oobe_configuration_client.h"
#include "ui/base/ime/ash/input_method_manager.h"
#include "ui/base/ime/ash/input_method_util.h"

namespace ash {

// static
OobeConfiguration* OobeConfiguration::instance = nullptr;
bool OobeConfiguration::skip_check_for_testing_ = false;

OobeConfiguration::OobeConfiguration() : check_completed_(false) {
  CHECK(!OobeConfiguration::Get(), base::NotFatalUntil::M161);
  OobeConfiguration::instance = this;
}

OobeConfiguration::~OobeConfiguration() {
  CHECK_EQ(instance, this, base::NotFatalUntil::M161);
  OobeConfiguration::instance = nullptr;
}

// static
OobeConfiguration* OobeConfiguration::Get() {
  return OobeConfiguration::instance;
}

void OobeConfiguration::AddAndFireObserver(Observer* observer) {
  observer_list_.AddObserver(observer);
  if (check_completed_) {
    observer->OnOobeConfigurationChanged();
  }
}

void OobeConfiguration::RemoveObserver(Observer* observer) {
  observer_list_.RemoveObserver(observer);
}

bool OobeConfiguration::CheckCompleted() const {
  return check_completed_;
}

void OobeConfiguration::ResetConfiguration() {
  configuration_ = base::DictValue();
  if (check_completed_) {
    NotifyObservers();
  }
}

void OobeConfiguration::CheckConfiguration(bool is_device_registered) {
  if (skip_check_for_testing_) {
    return;
  }
  service_wait_timer_.Stop();
  weak_factory_.InvalidateWeakPtrs();

  if (is_device_registered) {
    OnConfigurationCheck(/*has_configuration=*/false, std::string());
    return;
  }

  service_wait_timer_.Start(
      FROM_HERE, kWaitForServiceTimeout,
      base::BindOnce(&OobeConfiguration::OnServiceWaitTimeout,
                     weak_factory_.GetWeakPtr()));
  OobeConfigurationClient::Get()->WaitForServiceToBeAvailable(base::BindOnce(
      &OobeConfiguration::OnServiceAvailable, weak_factory_.GetWeakPtr()));
}

void OobeConfiguration::OnServiceAvailable(bool service_is_available) {
  service_wait_timer_.Stop();
  if (!service_is_available) {
    LOG(WARNING) << "OobeConfigRestore service is not available.";
    OnConfigurationCheck(/*has_configuration=*/false, std::string());
    return;
  }

  OobeConfigurationClient::Get()->CheckForOobeConfiguration(base::BindOnce(
      &OobeConfiguration::OnConfigurationCheck, weak_factory_.GetWeakPtr()));
}

void OobeConfiguration::OnServiceWaitTimeout() {
  LOG(WARNING) << "Timed out waiting for OobeConfigRestore service.";
  weak_factory_.InvalidateWeakPtrs();
  OnConfigurationCheck(/*has_configuration=*/false, std::string());
}

void OobeConfiguration::OnConfigurationCheck(bool has_configuration,
                                             const std::string& configuration) {
  check_completed_ = true;
  if (!has_configuration) {
    NotifyObservers();
    return;
  }

  auto parsed_json = base::JSONReader::ReadAndReturnValueWithError(
      configuration,
      base::JSON_PARSE_CHROMIUM_EXTENSIONS | base::JSON_ALLOW_TRAILING_COMMAS);
  if (!parsed_json.has_value()) {
    LOG(ERROR) << "Error parsing OOBE configuration: "
               << parsed_json.error().message;
  } else if (!parsed_json->is_dict()) {
    LOG(ERROR) << "Configuration should be a dictionary";
  } else if (!configuration::ValidateConfiguration(parsed_json->GetDict())) {
    LOG(ERROR) << "Invalid OOBE configuration";
  } else {
    configuration_ = std::move(*parsed_json).TakeDict();
    UpdateConfigurationValues();
  }
  NotifyObservers();
}

void OobeConfiguration::UpdateConfigurationValues() {
  if (std::optional<std::string_view> ime_value =
          configuration_.FindStr(configuration::kInputMethod)) {
    auto* imm = input_method::InputMethodManager::Get();
    configuration_.Set(
        configuration::kInputMethod,
        imm->GetInputMethodUtil()->GetMigratedInputMethod(*ime_value));
  }
}

void OobeConfiguration::NotifyObservers() {
  for (auto& observer : observer_list_) {
    observer.OnOobeConfigurationChanged();
  }
}

}  // namespace ash
