// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_COMPONENTS_DBUS_FWUPD_DBUS_CONSTANTS_H_
#define CHROMEOS_ASH_COMPONENTS_DBUS_FWUPD_DBUS_CONSTANTS_H_

#include <cstdint>

namespace ash {

inline constexpr char kFwupdServiceName[] = "org.freedesktop.fwupd";
inline constexpr char kFwupdServicePath[] = "/";
inline constexpr char kFwupdServiceInterface[] = "org.freedesktop.fwupd";
inline constexpr char kFwupdDeviceAddedSignalName[] = "DeviceAdded";
inline constexpr char kFwupdDeviceRequestReceivedSignalName[] = "DeviceRequest";
inline constexpr char kFwupdGetUpgradesMethodName[] = "GetUpgrades";
inline constexpr char kFwupdGetDevicesMethodName[] = "GetDevices";
inline constexpr char kFwupdInstallMethodName[] = "Install";
inline constexpr char kFwupdSetFeatureFlagsMethodName[] = "SetFeatureFlags";
inline constexpr char kFwupdUpdateMetadataMethodName[] = "UpdateMetadata";

// Names of keys returned by the "DeviceRequest" signal:
// The RequestID is stored in the AppstreamId key in fwupd for legacy reasons.
inline constexpr char kFwupdDeviceRequestKey_AppstreamId[] = "AppstreamId";
inline constexpr char kFwupdDeviceRequestKey_Created[] = "Created";
inline constexpr char kFwupdDeviceRequestKey_DeviceId[] = "DeviceId";
inline constexpr char kFwupdDeviceRequestKey_UpdateMessage[] = "UpdateMessage";
inline constexpr char kFwupdDeviceRequestKey_RequestKind[] = "RequestKind";

// Possible values for the "AppstreamId" key (a.k.a. DeviceRequestId) in a
// DeviceRequest signal
inline constexpr char kFwupdDeviceRequestId_DoNotPowerOff[] =
    "org.freedesktop.fwupd.request.do-not-power-off";
inline constexpr char kFwupdDeviceRequestId_InsertUSBCable[] =
    "org.freedesktop.fwupd.request.insert-usb-cable";
inline constexpr char kFwupdDeviceRequestId_PressUnlock[] =
    "org.freedesktop.fwupd.request.press-unlock";
inline constexpr char kFwupdDeviceRequestId_RemoveReplug[] =
    "org.freedesktop.fwupd.request.remove-replug";
inline constexpr char kFwupdDeviceRequestId_RemoveUSBCable[] =
    "org.freedesktop.fwupd.request.remove-usb-cable";
inline constexpr char kFwupdDeviceRequestId_ReplugInstall[] =
    "org.freedesktop.fwupd.replug-install";
inline constexpr char kFwupdDeviceRequestId_ReplugPower[] =
    "org.freedesktop.fwupd.replug-power";

inline constexpr char kFwupdErrorName_Internal[] =
    "org.freedesktop.fwupd.Internal";
inline constexpr char kFwupdErrorName_VersionNewer[] =
    "org.freedesktop.fwupd.VersionNewer";
inline constexpr char kFwupdErrorName_VersionSame[] =
    "org.freedesktop.fwupd.VersionSame";
inline constexpr char kFwupdErrorName_AlreadyPending[] =
    "org.freedesktop.fwupd.AlreadyPending";
inline constexpr char kFwupdErrorName_AuthFailed[] =
    "org.freedesktop.fwupd.AuthFailed";
inline constexpr char kFwupdErrorName_Read[] = "org.freedesktop.fwupd.Read";
inline constexpr char kFwupdErrorName_Write[] = "org.freedesktop.fwupd.Write";
inline constexpr char kFwupdErrorName_InvalidFile[] =
    "org.freedesktop.fwupd.InvalidFile";
inline constexpr char kFwupdErrorName_NotFound[] =
    "org.freedesktop.fwupd.NotFound";
inline constexpr char kFwupdErrorName_NothingToDo[] =
    "org.freedesktop.fwupd.NothingToDo";
inline constexpr char kFwupdErrorName_NotSupported[] =
    "org.freedesktop.fwupd.NotSupported";
inline constexpr char kFwupdErrorName_SignatureInvalid[] =
    "org.freedesktop.fwupd.SignatureInvalid";
inline constexpr char kFwupdErrorName_AcPowerRequired[] =
    "org.freedesktop.fwupd.AcPowerRequired";
inline constexpr char kFwupdErrorName_PermissionDenied[] =
    "org.freedesktop.fwupd.PermissionDenied";
inline constexpr char kFwupdErrorName_BrokenSystem[] =
    "org.freedesktop.fwupd.BrokenSystem";
inline constexpr char kFwupdErrorName_BatteryLevelTooLow[] =
    "org.freedesktop.fwupd.BatteryLevelTooLow";
inline constexpr char kFwupdErrorName_NeedsUserAction[] =
    "org.freedesktop.fwupd.NeedsUserAction";
inline constexpr char kFwupdErrorName_AuthExpired[] =
    "org.freedesktop.fwupd.AuthExpired";

// "1" is the bitflag for an internal device. Defined here:
// https://github.com/fwupd/fwupd/blob/main/libfwupd/fwupd-enums.h
inline constexpr uint64_t kInternalDeviceFlag = 1;
// "100000000"(9th bit) is the bit representing FWUPD_DEVICE_FLAG_NEEDS_REBOOT
// in FwupdDeviceFlags. It signifies whether the device requires a system reboot
// to apply a firmware update.
// Defined here:
// https://github.com/fwupd/fwupd/blob/main/libfwupd/fwupd-enums.h#L304-L311
inline constexpr uint64_t kNeedsRebootDeviceFlag = 1llu << 8;

// "100000000"(9th bit) is the bit release flag for a trusted report.
// Defined here: https://github.com/fwupd/fwupd/blob/main/libfwupd/fwupd-enums.h
inline constexpr uint64_t kTrustedReportsReleaseFlag = 1llu << 8;

// "10000"(5th bit) is the fwupd feature flag to allow interactive requests.
// Defined here: https://github.com/fwupd/fwupd/blob/main/libfwupd/fwupd-enums.h
inline constexpr uint64_t kRequestsFeatureFlag = 1llu << 4;

}  // namespace ash

#endif  // CHROMEOS_ASH_COMPONENTS_DBUS_FWUPD_DBUS_CONSTANTS_H_
