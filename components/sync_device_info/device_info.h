// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_DEVICE_INFO_DEVICE_INFO_H_
#define COMPONENTS_SYNC_DEVICE_INFO_DEVICE_INFO_H_

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <variant>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/time/time.h"
#include "base/types/strong_alias.h"
#include "components/desktop_to_mobile_promos/features.h"
#include "components/sync/base/data_type.h"

namespace syncer {

// A class that holds information regarding the properties of a device.
class DeviceInfo {
 public:
  // Deprecated device type enum. New code should prefer OsType + FormFactor.
  // Maps to sync_pb::SyncEnums::DeviceType.
  // LINT.IfChange(DeviceType)
  enum class DeviceType {
    kUnset,
    kWindows,
    kMac,
    kLinux,
    kChromeOS,
    kOther,
    kPhone,
    kTablet,
  };
  // LINT.ThenChange(/components/sync/protocol/sync_enums.proto:DeviceType)

  // Type of message sent to the receiving device for the send tab to self
  // feature. Maps to sync_pb::SyncEnums::SendTabReceivingType.
  // LINT.IfChange(SendTabReceivingType)
  enum class SendTabReceivingType {
    // Send tab notification can be received as an in-app message. This is the
    // default value.
    kChromeOrUnspecified,
    // Send tab notification can be received as a push notification and/or
    // in-app message.
    kChromeAndPushNotification,
  };
  // LINT.ThenChange(/components/sync/protocol/sync_enums.proto:SendTabReceivingType)

  // Features that can be enabled for sharing on a device.
  // Maps to sync_pb::SharingSpecificFields::EnabledFeatures.
  // WARNING: Do not renumber these values. They are persisted to prefs
  // (see SharingSyncPreference) and must remain stable.
  // LINT.IfChange(SharingFeature)
  enum class SharingFeature {
    kUnknown = 0,
    kSmsFetcher = 3,
    kRemoteCopy = 4,
    // kClickToCallV2 = 7,  // Deprecated, do not reuse.
    // kSharedClipboardV2 = 8,  // Deprecated, do not reuse.
    kOptimizationGuidePushNotification = 9,
    kOneTimeTokenBackendNotification = 10,
    kGlicExperimentalTriggering = 11,
    kBrowserActuator = 12,
  };
  // LINT.ThenChange(/components/sync/protocol/device_info_specifics.proto:EnabledFeatures)

  // A struct that holds information regarding to FCM web push.
  struct SharingTargetInfo {
    // FCM registration token of device.
    std::string fcm_token;

    // Public key for Sharing message encryption[RFC8291].
    std::string p256dh;

    // Auth secret for Sharing message encryption[RFC8291].
    std::string auth_secret;

    bool operator==(const SharingTargetInfo& other) const;
  };

  // A struct that holds information regarding to Sharing features.
  struct SharingInfo {
    // NotReady indicates that more time is needed to calculate the
    // SharingInfo.
    using NotReady =
        base::StrongAlias<class SharingInfoNotReadyTag, std::monostate>;
    using StatusOrInfo = std::variant<NotReady, std::optional<SharingInfo>>;

    SharingInfo(SharingTargetInfo sharing_target_info,
                std::string chime_representative_target_id,
                std::set<SharingFeature> enabled_features);
    SharingInfo(const SharingInfo& other);
    SharingInfo(SharingInfo&& other);
    SharingInfo& operator=(const SharingInfo& other);
    ~SharingInfo();

    // Target info using Sharing sender ID.
    SharingTargetInfo sender_id_target_info;

    // Identifier used to send messages to a specific device through Chime.
    std::string chime_representative_target_id;

    // Set of Sharing features enabled on the device.
    std::set<SharingFeature> enabled_features;

    bool operator==(const SharingInfo& other) const;
  };

  struct PhoneAsASecurityKeyInfo {
    // NotReady indicates that more time is needed to calculate the
    // PhoneAsASecurityKeyInfo.
    using NotReady = base::StrongAlias<class NotReadyTag, std::monostate>;
    // NoSupport indicates that phone-as-a-security-key cannot be supported.
    using NoSupport = base::StrongAlias<class NoSupportTag, std::monostate>;
    using StatusOrInfo =
        std::variant<NotReady, NoSupport, PhoneAsASecurityKeyInfo>;

    PhoneAsASecurityKeyInfo();
    PhoneAsASecurityKeyInfo(const PhoneAsASecurityKeyInfo& other);
    PhoneAsASecurityKeyInfo(PhoneAsASecurityKeyInfo&& other);
    PhoneAsASecurityKeyInfo& operator=(const PhoneAsASecurityKeyInfo& other);
    ~PhoneAsASecurityKeyInfo();

    // NonRotatingFieldsEqual returns true if this object is equal to |other|,
    // ignoring the |id| and |secret| fields, which update based on the current
    // time.
    bool NonRotatingFieldsEqual(const PhoneAsASecurityKeyInfo& other) const;

    // The domain of the tunnel service. See
    // |device::cablev2::tunnelserver::DecodeDomain| to decode this value.
    uint16_t tunnel_server_domain;
    // contact_id is an opaque value that is sent to the tunnel service in order
    // to identify the caBLEv2 authenticator.
    std::vector<uint8_t> contact_id;
    // secret is the shared secret that authenticates the desktop to the
    // authenticator.
    std::array<uint8_t, 32> secret;
    // id identifies the secret so that the phone knows which secret to use
    // for a given connection.
    uint32_t id;
    // peer_public_key_x962 is the authenticator's public key.
    std::array<uint8_t, 65> peer_public_key_x962;
  };

  // Holds the device's public key used for Personal Context HPKE payload
  // encryption.
  struct PersonalContextInfo {
    // NotReady indicates that more time is needed to calculate the
    // PersonalContextInfo.
    using NotReady =
        base::StrongAlias<class PersonalContextNotReadyTag, std::monostate>;
    // NotEligible indicates that the device/profile is not eligible for
    // Personal Context encryption.
    using NotEligible =
        base::StrongAlias<class PersonalContextNotEligibleTag, std::monostate>;
    using StatusOrInfo =
        std::variant<NotReady, NotEligible, PersonalContextInfo>;

    // Serialized proto bytes of tink.Keyset.
    std::vector<uint8_t> serialized_tink_keyset;

    // Whether the device supports any SPII entity types (e.g. passport or
    // driver's license).
    bool eligible_for_spii = false;

    friend bool operator==(const PersonalContextInfo&,
                           const PersonalContextInfo&) = default;
  };

  // Holds the public key that verifies this device's co-location proofs for
  // local browser actuation.
  struct BrowserActuatorInfo {
    // Serialized tink.Keyset with the key that verifies co-location proofs.
    // Not synced when empty.
    std::vector<uint8_t> colocation_serialized_tink_keyset;

    friend bool operator==(const BrowserActuatorInfo&,
                           const BrowserActuatorInfo&) = default;
  };

  //
  // A Java counterpart will be generated for this enum.
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.components.sync_device_info
  //
  enum class OsType {
    kUnknown = 0,
    kWindows = 1,
    kMac = 2,
    kLinux = 3,
    kChromeOsAsh = 4,
    kAndroid = 5,
    kIOS = 6,
    kChromeOsLacros = 7,
    kFuchsia = 8
  };

  //
  // A Java counterpart will be generated for this enum.
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.components.sync_device_info
  //
  // LINT.IfChange(FormFactor)
  enum class FormFactor {
    kUnknown = 0,
    kDesktop = 1,
    kPhone = 2,
    kTablet = 3,
    kAutomotive = 4,
    kWearable = 5,
    kTv = 6,
  };
  // LINT.ThenChange(//chrome/browser/resources/settings/people_page/device_tab_visibility_browser_proxy.ts:FormFactor)

  // Tracks the per-device user opt-in and readiness state for the Glic
  // experimental triggering feature.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(GlicExperimentalTriggeringState)
  enum class GlicExperimentalTriggeringState {
    kUnavailable = 0,
    kNeedsOptIn = 1,
    kReady = 2,
    kMaxValue = kReady,
  };
  // LINT.ThenChange(//components/sync/protocol/sync_enums.proto:GlicExperimentalTriggeringState,
  // //tools/metrics/histograms/metadata/glic/enums.xml:GlicExperimentalTriggeringState)

  // Holds the device's Glic experimental triggering state, protocol version,
  // and capabilities, or `NotReady` while startup dependencies are still
  // initializing.
  struct GlicExperimentalTriggeringInfo {
    using NotReady =
        base::StrongAlias<class GlicExperimentalTriggeringNotReadyTag,
                          std::monostate>;
    using StatusOrInfo = std::variant<NotReady, GlicExperimentalTriggeringInfo>;

    GlicExperimentalTriggeringInfo();
    GlicExperimentalTriggeringInfo(GlicExperimentalTriggeringState state,
                                   std::optional<int> version,
                                   base::flat_set<std::string> capabilities);
    GlicExperimentalTriggeringInfo(const GlicExperimentalTriggeringInfo&);
    GlicExperimentalTriggeringInfo& operator=(
        const GlicExperimentalTriggeringInfo&);
    GlicExperimentalTriggeringInfo(GlicExperimentalTriggeringInfo&&) noexcept;
    GlicExperimentalTriggeringInfo& operator=(GlicExperimentalTriggeringInfo&&);
    ~GlicExperimentalTriggeringInfo();

    GlicExperimentalTriggeringState state =
        GlicExperimentalTriggeringState::kUnavailable;
    std::optional<int> version;
    base::flat_set<std::string> capabilities;
  };

  DeviceInfo(
      const std::string& guid,
      const std::string& client_name,
      const std::string& chrome_version,
      const std::string& sync_user_agent,
      DeviceType device_type,
      OsType os_type,
      FormFactor form_factor,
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
      std::optional<BrowserActuatorInfo> browser_actuator_info);

  DeviceInfo& operator=(const DeviceInfo&) = delete;

  ~DeviceInfo();

  std::unique_ptr<DeviceInfo> DeepCopyForTesting() const;

  // Sync specific unique identifier for the device. Note if a device
  // is wiped and sync is set up again this id WILL be different.
  // The same device might have more than 1 guid if the device has multiple
  // accounts syncing.
  const std::string& guid() const;

  // The host name for the client.
  const std::string& client_name() const;

  // Chrome version string.
  const std::string& chrome_version() const;

  // The user agent is the combination of OS type, chrome version and which
  // channel of chrome(stable or beta). For more information see
  // |LocalDeviceInfoProviderImpl::MakeUserAgentForSyncApi|.
  const std::string& sync_user_agent() const;

  // Third party visible id for the device. See |public_id_| for more details.
  const std::string& public_id() const;

  // Device Type.
  DeviceType device_type() const;

  // Returns the OS of this device.
  OsType os_type() const;

  // Returns the device type (form-factor).
  FormFactor form_factor() const;

  // Device_id that is stable until user signs out. This device_id is used for
  // annotating login scoped refresh token.
  const std::string& signin_scoped_device_id() const;

  // The device manufacturer name.
  const std::string& manufacturer_name() const;

  // The device model name.
  const std::string& model_name() const;

  // Returns unique hardware class string which details the
  // HW combination of a ChromeOS device. Returns empty on other OS devices or
  // when UMA is disabled.
  const std::string& full_hardware_class() const;

  // Prefix of the android.os.Build.FINGERPRINT. Populated on Android.
  const std::optional<std::string>& android_os_build_fingerprint_prefix() const;

  // Returns the time at which this device was last updated to the sync servers.
  base::Time last_updated_timestamp() const;

  // Returns the interval with which this device is updated to the sync servers
  // if online and while sync is actively running (e.g. excludes backgrounded
  // apps on Android).
  base::TimeDelta pulse_interval() const;

  // Enabled message types for the receiving side of the SendTabToSelf feature.
  // If not set, the in-app message type will be assumed.
  SendTabReceivingType send_tab_to_self_receiving_type() const;

  // Returns Sharing related info of the device.
  const std::optional<SharingInfo>& sharing_info() const;

  const std::optional<PhoneAsASecurityKeyInfo>& paask_info() const;

  const std::optional<PersonalContextInfo>& personal_context_info() const;

  const std::optional<BrowserActuatorInfo>& browser_actuator_info() const;

  // Returns the FCM registration token for sync invalidations.
  const std::string& fcm_registration_token() const;

  // Returns the data types for which this device receives invalidations.
  // `CrossDeviceTabsServiceImpl` also relies on `SESSIONS` being included here
  // whenever tab sync is enabled on a remote device (M156+ on Android, all
  // versions elsewhere) to infer remote tab-sync state.
  const DataTypeSet& interested_data_types() const;

  // Returns the time at which this device was last signed into the device.
  std::optional<base::Time> auto_sign_out_last_signin_timestamp() const;

  // Whether the receiving side of the Desktop to iOS Promo feature is enabled.
  // TODO(crbug.com/438769954): Remove these fields once kMobilePromoOnDesktop
  // is cleaned up.
  bool desktop_to_ios_promo_receiving_enabled() const;
  const MobilePromoOnDesktopPromoTypeSet& desktop_to_ios_promo_receiving_types()
      const;

  // Returns the experimental triggering state for Glic.
  GlicExperimentalTriggeringState glic_experimental_triggering_state() const;

  // Returns the capability version of the experimental triggering protocol for
  // Glic, or std::nullopt if unavailable.
  std::optional<int> glic_experimental_triggering_version() const;

  // Returns the capabilities supported for Glic experimental triggering.
  const base::flat_set<std::string>& glic_experimental_triggering_capabilities()
      const;

  const std::optional<std::string>& server_determined_model_name() const;

  // Apps can set ids for a device that is meaningful to them but
  // not unique enough so the user can be tracked. Exposing |guid|
  // would lead to a stable unique id for a device which can potentially
  // be used for tracking.
  void set_public_id(const std::string& id);

  void set_full_hardware_class(const std::string& full_hardware_class);

  void set_send_tab_to_self_receiving_type(SendTabReceivingType new_value);

  void set_sharing_info(const std::optional<SharingInfo>& sharing_info);

  void set_paask_info(std::optional<PhoneAsASecurityKeyInfo>&& paask_info);

  void set_personal_context_info(
      std::optional<PersonalContextInfo> personal_context_info);

  void set_browser_actuator_info(
      std::optional<BrowserActuatorInfo> browser_actuator_info);

  void set_client_name(const std::string& client_name);

  void set_fcm_registration_token(const std::string& fcm_token);

  void set_interested_data_types(const DataTypeSet& data_types);

  void set_auto_sign_out_last_signin_timestamp(std::optional<base::Time> time);

  void set_desktop_to_ios_promo_receiving_enabled(bool new_value);
  void set_desktop_to_ios_promo_receiving_types(
      const MobilePromoOnDesktopPromoTypeSet& new_types);

  // Sets the experimental triggering state for Glic.
  void set_glic_experimental_triggering_state(
      GlicExperimentalTriggeringState state);

  // Sets the capability version of the experimental triggering protocol for
  // Glic. Pass std::nullopt if unavailable.
  void set_glic_experimental_triggering_version(std::optional<int> version);

  // Sets the capabilities supported for Glic experimental triggering.
  void set_glic_experimental_triggering_capabilities(
      base::flat_set<std::string> capabilities);

 private:
  // Used by DeepCopyForTesting().
  DeviceInfo(const DeviceInfo& other);

  const std::string guid_;

  std::string client_name_;

  const std::string chrome_version_;

  const std::string sync_user_agent_;

  const DeviceType device_type_;

  const OsType os_type_;

  const FormFactor form_factor_;

  const std::string signin_scoped_device_id_;

  // Exposing |guid| would lead to a stable unique id for a device which
  // can potentially be used for tracking. Public ids are privacy safe
  // ids in that the same device will have different id for different apps
  // and they are also reset when app/extension is uninstalled.
  std::string public_id_;

  const std::string manufacturer_name_;

  const std::string model_name_;

  const std::optional<std::string> server_determined_model_name_;

  std::string full_hardware_class_;

  const std::optional<std::string> android_os_build_fingerprint_prefix_;

  const base::Time last_updated_timestamp_;

  const base::TimeDelta pulse_interval_;

  SendTabReceivingType send_tab_to_self_receiving_type_;

  std::optional<SharingInfo> sharing_info_;

  std::optional<PhoneAsASecurityKeyInfo> paask_info_;

  // An FCM registration token obtained by sync invalidations service.
  std::string fcm_registration_token_;

  // Data types for which this device receives invalidations.
  DataTypeSet interested_data_types_;

  std::optional<base::Time> auto_sign_out_last_signin_timestamp_;

  // Tracks whether the Desktop to iOS Promo feature is enabled on the device.
  // `desktop_to_ios_promo_receiving_enabled_` is maintained for backwards
  // compatibility with older iOS clients that do not yet support granular
  // promo types. It now acts as a legacy fallback representing the original
  // promos: kAllPromos, kAutofillPromo (Passwords), and kESBPromo.
  // `desktop_to_ios_promo_receiving_types_` specifies the exact
  // types of promos the device is eligible to receive.
  // TODO(crbug.com/438769954): Remove the boolean field once the granular
  // promo types feature is fully launched.
  bool desktop_to_ios_promo_receiving_enabled_;
  MobilePromoOnDesktopPromoTypeSet desktop_to_ios_promo_receiving_types_;

  // The opt-in state of Glic experimental triggering for the device.
  GlicExperimentalTriggeringState glic_experimental_triggering_state_;

  // The version of the Glic experimental triggering protocol supported by the
  // device.
  std::optional<int> glic_experimental_triggering_version_;

  // The capabilities supported for Glic experimental triggering.
  base::flat_set<std::string> glic_experimental_triggering_capabilities_;

  std::optional<PersonalContextInfo> personal_context_info_;

  std::optional<BrowserActuatorInfo> browser_actuator_info_;

  // NOTE: when adding a member, don't forget to update
  // |IsStoredLocalDeviceInfoStillAccurate| in device_info_sync_bridge.cc or
  // else changes in that member might not trigger uploads of updated
  // DeviceInfos.
};

}  // namespace syncer

#endif  // COMPONENTS_SYNC_DEVICE_INFO_DEVICE_INFO_H_
