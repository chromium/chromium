// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_device_info/device_info.h"

#include <optional>
#include <utility>

#include "base/memory/ptr_util.h"

namespace syncer {

bool DeviceInfo::SharingTargetInfo::operator==(
    const SharingTargetInfo& other) const {
  return fcm_token == other.fcm_token && p256dh == other.p256dh &&
         auth_secret == other.auth_secret;
}

DeviceInfo::SharingInfo::SharingInfo(SharingTargetInfo sender_id_target_info,
                                     std::string chime_representative_target_id,
                                     std::set<SharingFeature> enabled_features)
    : sender_id_target_info(std::move(sender_id_target_info)),
      chime_representative_target_id(std::move(chime_representative_target_id)),
      enabled_features(std::move(enabled_features)) {}

DeviceInfo::SharingInfo::SharingInfo(const SharingInfo& other) = default;

DeviceInfo::SharingInfo::SharingInfo(SharingInfo&& other) = default;

DeviceInfo::SharingInfo& DeviceInfo::SharingInfo::operator=(
    const SharingInfo& other) = default;

DeviceInfo::SharingInfo::~SharingInfo() = default;

bool DeviceInfo::SharingInfo::operator==(const SharingInfo& other) const {
  return sender_id_target_info == other.sender_id_target_info &&
         chime_representative_target_id ==
             other.chime_representative_target_id &&
         enabled_features == other.enabled_features;
}

DeviceInfo::PhoneAsASecurityKeyInfo::PhoneAsASecurityKeyInfo() = default;
DeviceInfo::PhoneAsASecurityKeyInfo::PhoneAsASecurityKeyInfo(
    const DeviceInfo::PhoneAsASecurityKeyInfo& other) = default;
DeviceInfo::PhoneAsASecurityKeyInfo::PhoneAsASecurityKeyInfo(
    DeviceInfo::PhoneAsASecurityKeyInfo&& other) = default;
DeviceInfo::PhoneAsASecurityKeyInfo&
DeviceInfo::PhoneAsASecurityKeyInfo::operator=(
    const DeviceInfo::PhoneAsASecurityKeyInfo& other) = default;
DeviceInfo::PhoneAsASecurityKeyInfo::~PhoneAsASecurityKeyInfo() = default;

bool DeviceInfo::PhoneAsASecurityKeyInfo::NonRotatingFieldsEqual(
    const PhoneAsASecurityKeyInfo& other) const {
  // secret and id are deliberately not tested. This is because their values are
  // based on the current time, but they should not cause an upload of the
  // local device's DeviceInfo.
  return tunnel_server_domain == other.tunnel_server_domain &&
         contact_id == other.contact_id &&
         peer_public_key_x962 == other.peer_public_key_x962;
}

DeviceInfo::GlicExperimentalTriggeringInfo::GlicExperimentalTriggeringInfo() =
    default;
DeviceInfo::GlicExperimentalTriggeringInfo::GlicExperimentalTriggeringInfo(
    GlicExperimentalTriggeringState state,
    std::optional<int> version,
    base::flat_set<std::string> capabilities)
    : state(state), version(version), capabilities(std::move(capabilities)) {}
DeviceInfo::GlicExperimentalTriggeringInfo::GlicExperimentalTriggeringInfo(
    const GlicExperimentalTriggeringInfo& other) = default;
DeviceInfo::GlicExperimentalTriggeringInfo&
DeviceInfo::GlicExperimentalTriggeringInfo::operator=(
    const GlicExperimentalTriggeringInfo& other) = default;
DeviceInfo::GlicExperimentalTriggeringInfo::GlicExperimentalTriggeringInfo(
    GlicExperimentalTriggeringInfo&& other) noexcept = default;
DeviceInfo::GlicExperimentalTriggeringInfo&
DeviceInfo::GlicExperimentalTriggeringInfo::operator=(
    GlicExperimentalTriggeringInfo&& other) = default;
DeviceInfo::GlicExperimentalTriggeringInfo::~GlicExperimentalTriggeringInfo() =
    default;

DeviceInfo::DeviceInfo(
    const std::string& guid,
    const std::string& client_name,
    const std::string& chrome_version,
    const std::string& sync_user_agent,
    const DeviceType device_type,
    const OsType os_type,
    const FormFactor form_factor,
    const std::string& signin_scoped_device_id,
    const std::string& manufacturer_name,
    const std::string& model_name,
    std::optional<std::string> server_determined_model_name,
    const std::string& full_hardware_class,
    base::Time last_updated_timestamp,
    base::TimeDelta pulse_interval,
    SendTabReceivingType send_tab_to_self_receiving_type,
    const std::optional<SharingInfo>& sharing_info,
    const std::optional<PhoneAsASecurityKeyInfo>& paask_info,
    const std::string& fcm_registration_token,
    const DataTypeSet& interested_data_types,
    std::optional<base::Time> auto_sign_out_last_signin_timestamp,
    bool desktop_to_ios_promo_receiving_enabled,
    const MobilePromoOnDesktopPromoTypeSet&
        desktop_to_ios_promo_receiving_types,
    GlicExperimentalTriggeringState glic_experimental_triggering_state,
    std::optional<int> glic_experimental_triggering_version,
    base::flat_set<std::string> glic_experimental_triggering_capabilities,
    std::optional<std::string> android_os_build_fingerprint_prefix,
    std::optional<PersonalContextInfo> personal_context_info,
    std::optional<BrowserActuatorInfo> browser_actuator_info)
    : guid_(guid),
      client_name_(client_name),
      chrome_version_(chrome_version),
      sync_user_agent_(sync_user_agent),
      device_type_(device_type),
      os_type_(os_type),
      form_factor_(form_factor),
      signin_scoped_device_id_(signin_scoped_device_id),
      manufacturer_name_(manufacturer_name),
      model_name_(model_name),
      server_determined_model_name_(std::move(server_determined_model_name)),
      full_hardware_class_(full_hardware_class),
      android_os_build_fingerprint_prefix_(
          std::move(android_os_build_fingerprint_prefix)),
      last_updated_timestamp_(last_updated_timestamp),
      pulse_interval_(pulse_interval),
      send_tab_to_self_receiving_type_(send_tab_to_self_receiving_type),
      sharing_info_(sharing_info),
      paask_info_(paask_info),
      fcm_registration_token_(fcm_registration_token),
      interested_data_types_(interested_data_types),
      auto_sign_out_last_signin_timestamp_(auto_sign_out_last_signin_timestamp),
      desktop_to_ios_promo_receiving_enabled_(
          desktop_to_ios_promo_receiving_enabled),
      desktop_to_ios_promo_receiving_types_(
          desktop_to_ios_promo_receiving_types),
      glic_experimental_triggering_state_(glic_experimental_triggering_state),
      glic_experimental_triggering_version_(
          glic_experimental_triggering_version),
      glic_experimental_triggering_capabilities_(
          std::move(glic_experimental_triggering_capabilities)),
      personal_context_info_(std::move(personal_context_info)),
      browser_actuator_info_(std::move(browser_actuator_info)) {}

DeviceInfo::DeviceInfo(const DeviceInfo& other) = default;

DeviceInfo::~DeviceInfo() = default;

std::unique_ptr<DeviceInfo> DeviceInfo::DeepCopyForTesting() const {
  return base::WrapUnique(new DeviceInfo(*this));
}

const std::string& DeviceInfo::guid() const {
  return guid_;
}

const std::string& DeviceInfo::client_name() const {
  return client_name_;
}

const std::string& DeviceInfo::chrome_version() const {
  return chrome_version_;
}

const std::string& DeviceInfo::sync_user_agent() const {
  return sync_user_agent_;
}

const std::string& DeviceInfo::public_id() const {
  return public_id_;
}

DeviceInfo::DeviceType DeviceInfo::device_type() const {
  return device_type_;
}

DeviceInfo::OsType DeviceInfo::os_type() const {
  return os_type_;
}

DeviceInfo::FormFactor DeviceInfo::form_factor() const {
  return form_factor_;
}

const std::string& DeviceInfo::signin_scoped_device_id() const {
  return signin_scoped_device_id_;
}

const std::string& DeviceInfo::manufacturer_name() const {
  return manufacturer_name_;
}

const std::string& DeviceInfo::model_name() const {
  return model_name_;
}

const std::string& DeviceInfo::full_hardware_class() const {
  return full_hardware_class_;
}

const std::optional<std::string>&
DeviceInfo::android_os_build_fingerprint_prefix() const {
  return android_os_build_fingerprint_prefix_;
}

base::Time DeviceInfo::last_updated_timestamp() const {
  return last_updated_timestamp_;
}

base::TimeDelta DeviceInfo::pulse_interval() const {
  return pulse_interval_;
}

DeviceInfo::SendTabReceivingType DeviceInfo::send_tab_to_self_receiving_type()
    const {
  return send_tab_to_self_receiving_type_;
}

bool DeviceInfo::desktop_to_ios_promo_receiving_enabled() const {
  return desktop_to_ios_promo_receiving_enabled_;
}

const MobilePromoOnDesktopPromoTypeSet&
DeviceInfo::desktop_to_ios_promo_receiving_types() const {
  return desktop_to_ios_promo_receiving_types_;
}

DeviceInfo::GlicExperimentalTriggeringState
DeviceInfo::glic_experimental_triggering_state() const {
  return glic_experimental_triggering_state_;
}

std::optional<int> DeviceInfo::glic_experimental_triggering_version() const {
  return glic_experimental_triggering_version_;
}

const base::flat_set<std::string>&
DeviceInfo::glic_experimental_triggering_capabilities() const {
  return glic_experimental_triggering_capabilities_;
}

const std::optional<std::string>& DeviceInfo::server_determined_model_name()
    const {
  return server_determined_model_name_;
}

const std::optional<DeviceInfo::SharingInfo>& DeviceInfo::sharing_info() const {
  return sharing_info_;
}

const std::optional<DeviceInfo::PhoneAsASecurityKeyInfo>&
DeviceInfo::paask_info() const {
  return paask_info_;
}

const std::optional<DeviceInfo::PersonalContextInfo>&
DeviceInfo::personal_context_info() const {
  return personal_context_info_;
}

const std::optional<DeviceInfo::BrowserActuatorInfo>&
DeviceInfo::browser_actuator_info() const {
  return browser_actuator_info_;
}

const std::string& DeviceInfo::fcm_registration_token() const {
  return fcm_registration_token_;
}

const DataTypeSet& DeviceInfo::interested_data_types() const {
  return interested_data_types_;
}

std::optional<base::Time> DeviceInfo::auto_sign_out_last_signin_timestamp()
    const {
  return auto_sign_out_last_signin_timestamp_;
}

void DeviceInfo::set_public_id(const std::string& id) {
  public_id_ = id;
}

void DeviceInfo::set_full_hardware_class(
    const std::string& full_hardware_class) {
  full_hardware_class_ = full_hardware_class;
}

void DeviceInfo::set_send_tab_to_self_receiving_type(
    SendTabReceivingType new_value) {
  send_tab_to_self_receiving_type_ = new_value;
}

void DeviceInfo::set_desktop_to_ios_promo_receiving_enabled(bool new_value) {
  desktop_to_ios_promo_receiving_enabled_ = new_value;
}

void DeviceInfo::set_desktop_to_ios_promo_receiving_types(
    const MobilePromoOnDesktopPromoTypeSet& new_types) {
  desktop_to_ios_promo_receiving_types_ = new_types;
}

void DeviceInfo::set_glic_experimental_triggering_state(
    GlicExperimentalTriggeringState state) {
  glic_experimental_triggering_state_ = state;
}

void DeviceInfo::set_glic_experimental_triggering_version(
    std::optional<int> version) {
  glic_experimental_triggering_version_ = version;
}

void DeviceInfo::set_glic_experimental_triggering_capabilities(
    base::flat_set<std::string> capabilities) {
  glic_experimental_triggering_capabilities_ = std::move(capabilities);
}

void DeviceInfo::set_sharing_info(
    const std::optional<SharingInfo>& sharing_info) {
  sharing_info_ = sharing_info;
}

void DeviceInfo::set_paask_info(
    std::optional<PhoneAsASecurityKeyInfo>&& paask_info) {
  paask_info_ = std::move(paask_info);
}

void DeviceInfo::set_personal_context_info(
    std::optional<PersonalContextInfo> personal_context_info) {
  personal_context_info_ = std::move(personal_context_info);
}

void DeviceInfo::set_browser_actuator_info(
    std::optional<BrowserActuatorInfo> browser_actuator_info) {
  browser_actuator_info_ = std::move(browser_actuator_info);
}

void DeviceInfo::set_client_name(const std::string& client_name) {
  client_name_ = client_name;
}

void DeviceInfo::set_fcm_registration_token(const std::string& fcm_token) {
  fcm_registration_token_ = fcm_token;
}

void DeviceInfo::set_interested_data_types(const DataTypeSet& data_types) {
  interested_data_types_ = data_types;
}

void DeviceInfo::set_auto_sign_out_last_signin_timestamp(
    std::optional<base::Time> time) {
  auto_sign_out_last_signin_timestamp_ = time;
}

}  // namespace syncer
