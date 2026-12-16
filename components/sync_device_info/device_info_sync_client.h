// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_DEVICE_INFO_DEVICE_INFO_SYNC_CLIENT_H_
#define COMPONENTS_SYNC_DEVICE_INFO_DEVICE_INFO_SYNC_CLIENT_H_

#include <optional>
#include <string>

#include "components/desktop_to_mobile_promos/features.h"
#include "components/sync/base/data_type.h"
#include "components/sync/protocol/device_info_specifics.pb.h"
#include "components/sync_device_info/device_info.h"

namespace syncer {

// Interface for clients of DeviceInfoSyncService.
class DeviceInfoSyncClient {
 public:
  DeviceInfoSyncClient();

  DeviceInfoSyncClient(const DeviceInfoSyncClient&) = delete;
  DeviceInfoSyncClient& operator=(const DeviceInfoSyncClient&) = delete;

  virtual ~DeviceInfoSyncClient();

  virtual std::string GetSigninScopedDeviceId() const = 0;
  virtual DeviceInfo::SendTabReceivingType GetSendTabToSelfReceivingType()
      const = 0;
  // Returns sharing information for this device, `std::nullopt` if sharing
  // info is not available (clearing any previously stored value), or
  // `NotReady` if the information isn't ready yet and the previously stored
  // value should be preserved.
  virtual DeviceInfo::SharingInfo::StatusOrInfo GetLocalSharingInfo() const = 0;

  // Returns current FCM registration token if known, empty if the invalidation
  // service is not enabled. std::nullopt will be returned if the token has
  // been requested but hasn't been retrieved yet.
  virtual std::optional<std::string> GetFCMRegistrationToken() const = 0;

  // A list of enabled data types, std::nullopt if the invalidation service is
  // not initialized yet.
  virtual std::optional<DataTypeSet> GetInterestedDataTypes() const = 0;

  // Returns registration information for using a phone-as-a-security-key, or
  // else one of the special `Status` values to indicate that the information
  // isn't ready yet.
  virtual DeviceInfo::PhoneAsASecurityKeyInfo::StatusOrInfo
  GetPhoneAsASecurityKeyInfo() const = 0;

  // Returns whether a CrOS device has User Metric Analysis (UMA) enabled.
  // Returns false if method is called on non-CrOS device.
  virtual bool IsUmaEnabledOnCrOSDevice() const = 0;

  // Returns whether the receiving end of the Desktop to iOS promo is enabled.
  virtual bool GetDesktopToIOSPromoReceivingEnabled() const = 0;
  virtual MobilePromoOnDesktopPromoTypeSet GetDesktopToIOSPromoReceivingTypes()
      const = 0;

  // Returns the local Glic experimental triggering state, protocol version, and
  // capabilities, or `NotReady` while startup dependencies are still
  // initializing.
  virtual DeviceInfo::GlicExperimentalTriggeringInfo::StatusOrInfo
  GetGlicExperimentalTriggeringInfo() const = 0;

  // Returns Personal Context specific information for this device, or one of
  // the special `Status` values to indicate that the information isn't ready
  // yet or the device is not eligible.
  virtual DeviceInfo::PersonalContextInfo::StatusOrInfo
  GetLocalPersonalContextInfo() const = 0;

  // Returns browser actuation data to publish for this device, or
  // `std::nullopt` to publish none.
  virtual std::optional<DeviceInfo::BrowserActuatorInfo>
  GetLocalBrowserActuatorInfo() const;
};

}  // namespace syncer

#endif  // COMPONENTS_SYNC_DEVICE_INFO_DEVICE_INFO_SYNC_CLIENT_H_
