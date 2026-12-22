// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/device/public/cpp/device_features.h"

#include "build/build_config.h"
#include "services/device/public/cpp/geolocation/buildflags.h"

#if BUILDFLAG(IS_WIN)
#include "base/win/windows_version.h"
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_LINUX)
#include "base/metrics/field_trial_params.h"
#include "base/nix/xdg_util.h"
#include "build/config/linux/dbus/buildflags.h"
#endif  // BUILDFLAG(IS_LINUX)

namespace features {

// Enables an extra set of concrete sensors classes based on Generic Sensor API,
// which expose previously unexposed platform features, e.g. ALS or Magnetometer
BASE_FEATURE(kGenericSensorExtraClasses, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables an Allow/Ask/Block set of default permissions for sensors.
BASE_FEATURE(kSensorsAllowAskBlockPermissionModel,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Makes "ask" the initial default setting for sensors, instead of "allow".
// Only takes effect when `kSensorsAllowAskBlockPermissionModel` is also
// enabled, as "ask" is not a valid sensors setting otherwise.
BASE_FEATURE(kSensorsAskByDefault, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables browser-side privacy mitigations for generic sensors.
BASE_FEATURE(kSensorPrivacyMitigations, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables delivering sensor readings via Mojo IPC instead of shared memory.
BASE_FEATURE(kSensorsOverMojo, base::FEATURE_ENABLED_BY_DEFAULT);

// Expose serial port logical connection state and dispatch connection events
// for Bluetooth serial ports when the Bluetooth device connection state
// changes.
BASE_FEATURE(kSerialPortConnected,
#if !BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif  // !BUILDFLAG(IS_ANDROID)
);

// Restricts the sharing of C++ SerialPort and WritableStream instances across
// different DOMWrapperWorld contexts to prevent cross-world leaks.
BASE_FEATURE(kWebSerialWorldIsolatedCache, base::FEATURE_ENABLED_BY_DEFAULT);

// Avoid triggering the macOS Bluetooth permission prompt when
// navigator.serial.getPorts() is called and permission is undetermined.
BASE_FEATURE(kAvoidBluetoothPromptInGetPorts, base::FEATURE_ENABLED_BY_DEFAULT);

// This feature allows to dynamically introduce an additional list of devices
// blocked by WebUSB via a Finch parameter. This parameter should be specified
// in the Finch configuration to manage the list of blocked devices.
BASE_FEATURE(kWebUsbBlocklist,
             "WebUSBBlocklist",
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, WebUSB control transfers are blocked if they target a
// protected interface class, even if the recipient is not set to interface
// or endpoint. This protects devices which ignore this field.
BASE_FEATURE(kWebUsbProtectedClassControlTransferBlock,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, WebUSB control transfers enforce a positive matching allowlist
// for Standard requests (permitting only GET_STATUS, GET_DESCRIPTOR,
// GET_CONFIGURATION, GET_INTERFACE, SYNCH_FRAME). All other Standard requests
// are strictly blocked.
BASE_FEATURE(kWebUsbEnforceStandardRequestAllowlist,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, WebUSB rejects claiming interfaces that share endpoints with
// already claimed interfaces, and avoids overwriting endpoint mapping entries.
// See crbug.com/513167952.
BASE_FEATURE(kWebUsbHardenEndpointAliasing, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, UsbDeviceHandleUsbfs clears cached interface claims, endpoint
// mappings, and detached interface records on successful SetConfiguration()
// (even if the initiating handle closes while the ioctl is in flight), and
// DeviceImpl verifies that endpoints belong to an unblocked interface in the
// active configuration. See crbug.com/580840741.
BASE_FEATURE(kWebUsbClearClaimsOnSetConfiguration,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, accessing the navigator.hid attribute does not prevent the
// frame from entering the back forward cache.
BASE_FEATURE(kWebHidAttributeAllowsBackForwardCache,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_WIN)
// Enables the event-based approach for monitoring the Windows system-level
// location permission. If disabled, the polling approach is used.
BASE_FEATURE(kWinSystemLocationPermissionEventBased,
             base::FEATURE_ENABLED_BY_DEFAULT);
// Enables a fix for a HID issue where feature reports read from devices that
// do not use report IDs would incorrectly include an extra zero byte at the
// start of the report and truncate the last byte of the report.
BASE_FEATURE(kHidGetFeatureReportFix, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, UsbDeviceHandleWin will ensure that pending OVERLAPPED requests
// are not deleted until the kernel has signaled completion, even if the
// handle is closed.
BASE_FEATURE(kSafeUsbDeviceHandleWinClose, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, HidConnectionWin will ensure that pending OVERLAPPED requests
// are not deleted until the kernel has signaled completion, even if the
// connection is closed.
BASE_FEATURE(kSafeHidConnectionWinClose, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, SerialPortImpl will ensure that shared memory buffers backing
// pending OVERLAPPED requests are not unmapped until the kernel has signaled
// completion, even if the port is closed.
BASE_FEATURE(kSafeSerialPortImplWinClose, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, SerialDeviceEnumeratorWin reads the USB product and interface
// string descriptors from the hub driver to build the display name for
// USB-backed serial ports. When disabled the "bus reported device description"
// is used instead.
BASE_FEATURE(kSerialUsbDisplayNameWin, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, SerialIoHandlerWin also calls CancelIoEx() on a pending
// overlapped read when canceling it, in addition to PurgeComm(PURGE_RXABORT).
// Some drivers (e.g. Silicon Labs CP210x VCP 11.2.0.167) report success for
// PURGE_RXABORT without completing the pending read. Kill switch for
// https://crbug.com/583357789.
BASE_FEATURE(kSerialIoHandlerWinCancelIoEx, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN)

// Enables usage of the location provider manager to select between
// the operating system's location API or our network-based provider
// as the source of location data for Geolocation API.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
BASE_FEATURE(kLocationProviderManager, base::FEATURE_ENABLED_BY_DEFAULT);
#else
BASE_FEATURE(kLocationProviderManager, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_ANDROID)
// Enables registering & unregistering of the Battery Status Manager broadcast
// receiver to the background thread.
BASE_FEATURE(kBatteryStatusManagerBroadcastReceiverInBackground,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

// Modifies the internal allowlist behavior that enables privileged extensions
// to bypass the HID blocklist when accessing FIDO devices. When enabled,
// privileged extensions can access non-FIDO interfaces on known security keys.
BASE_FEATURE(kSecurityKeyHidInterfacesAreFido,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables recursive filtering of nested HID collections to prevent WebHID
// security bypasses (e.g., nested keyboards or FIDO keys).
BASE_FEATURE(kWebHidRecursiveFiltering, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, feature reports are checked to verify that the buffer size does
// not exceed the device's maximum feature report size plus the report ID
// prefix.
BASE_FEATURE(kHidValidateFeatureReportSize, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<device::mojom::LocationProviderManagerMode>::Option
    location_provider_manager_mode_options[] = {
        {device::mojom::LocationProviderManagerMode::kNetworkOnly,
         "NetworkOnly"},
        {device::mojom::LocationProviderManagerMode::kPlatformOnly,
         "PlatformOnly"},
        {device::mojom::LocationProviderManagerMode::kHybridPlatform,
         "HybridPlatform"},
        {device::mojom::LocationProviderManagerMode::kHybridPlatform2,
         "HybridPlatform2"},
};

#if BUILDFLAG(IS_MAC)
const base::FeatureParam<device::mojom::LocationProviderManagerMode>
    kLocationProviderManagerParam{
        &kLocationProviderManager, "LocationProviderManagerMode",
        device::mojom::LocationProviderManagerMode::kHybridPlatform,
        &location_provider_manager_mode_options};
#elif BUILDFLAG(IS_WIN)
const base::FeatureParam<device::mojom::LocationProviderManagerMode>
    kLocationProviderManagerParam{
        &kLocationProviderManager, "LocationProviderManagerMode",
        device::mojom::LocationProviderManagerMode::kPlatformOnly,
        &location_provider_manager_mode_options};
#else
const base::FeatureParam<device::mojom::LocationProviderManagerMode>
    kLocationProviderManagerParam{
        &kLocationProviderManager, "LocationProviderManagerMode",
        device::mojom::LocationProviderManagerMode::kNetworkOnly,
        &location_provider_manager_mode_options};
#endif  // BUILDFLAG(IS_MAC)

namespace {

#if BUILDFLAG(IS_WIN)
// Returns true if the OS provides the Windows location stack that Chromium's
// platform geolocation support depends on.
//
// Two separate pieces arrived in Windows 10, version 1903 (build 18362): the
// `Windows.Security.Authorization.AppCapabilityAccess` namespace used to query
// and observe the system-level location permission (which requires
// UniversalApiContract v8), and the Windows Location Platform that backs
// `LocationProviderWinrt`. Earlier releases, including Windows Server 2019
// (build 17763), provide neither. See crbug.com/540482875.
bool IsWindowsLocationPlatformSupported() {
  return base::win::GetVersion() >= base::win::Version::WIN10_19H1;
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_LINUX)
// Returns true if the location portal should be preferred over the network
// provider. On host installs the network provider (which scans Wi-Fi through
// NetworkManager) is more accurate than GeoClue, but Flatpak and Snap sandboxes
// have no NetworkManager access, so the network provider is limited to IP-based
// location there.
bool ShouldPreferLocationPortal() {
#if BUILDFLAG(USE_DBUS)
  return base::nix::GetAppSandbox() != base::nix::AppSandbox::kNone;
#else
  return false;
#endif  // BUILDFLAG(USE_DBUS)
}
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace

bool IsOsLevelGeolocationPermissionSupportEnabled() {
#if BUILDFLAG(IS_WIN)
  // Activating the AppCapability runtime class fails where it is unavailable,
  // so fall back to the legacy behavior of ignoring the system-level
  // permission on those versions.
  if (!IsWindowsLocationPlatformSupported()) {
    return false;
  }
#endif  // BUILDFLAG(IS_WIN)
#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
  return true;
#else
  return false;
#endif  // BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
}

device::mojom::LocationProviderManagerMode GetLocationProviderManagerMode() {
#if BUILDFLAG(IS_WIN)
  // Because `kPlatformOnly` has no fallback, leaving it selected where the
  // Windows Location Platform is unavailable makes every location request fail
  // with `kPositionUnavailable`. Use the network provider instead, which is the
  // behavior Windows had before the platform provider was enabled by default.
  if (!IsWindowsLocationPlatformSupported()) {
    return device::mojom::LocationProviderManagerMode::kNetworkOnly;
  }
#endif  // BUILDFLAG(IS_WIN)
#if BUILDFLAG(IS_LINUX)
  // The default mode depends on whether Chromium runs in a sandbox, which is
  // only known at runtime, so it can't be the `FeatureParam` default. An
  // explicitly configured mode (field trial or chrome://flags) still wins.
  if (base::FeatureList::IsEnabled(kLocationProviderManager) &&
      base::GetFieldTrialParamValueByFeature(kLocationProviderManager,
                                             kLocationProviderManagerParam.name)
          .empty()) {
    // `kHybridPlatform2` falls back to the network provider on technical portal
    // error, e.g. when the portal or its GeoClue backend is missing.
    return ShouldPreferLocationPortal()
               ? device::mojom::LocationProviderManagerMode::kHybridPlatform2
               : device::mojom::LocationProviderManagerMode::kNetworkOnly;
  }
#endif  // BUILDFLAG(IS_LINUX)
  return kLocationProviderManagerParam.Get();
}

// Controls whether Chrome will try to automatically detach kernel drivers when
// a USB interface is busy.
#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kAutomaticUsbDetach, base::FEATURE_ENABLED_BY_DEFAULT);
#elif BUILDFLAG(IS_LINUX)
BASE_FEATURE(kAutomaticUsbDetach, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
// Controls whether we report the product name (like macOS and Win)
// over the HID_NAME in the WebHID API.
BASE_FEATURE(kProductNameOverHidName, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_LINUX)
// When running in a Flatpak or Snap sandbox, acquire wake locks through the
// org.freedesktop.portal.Inhibit portal before falling back to the session bus
// APIs. Can be disabled as a kill switch if needed.
BASE_FEATURE(kWakeLockInhibitPortal, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_LINUX)

#if !BUILDFLAG(IS_WIN)
// Splits DTR and RTS control signals. See crbug.com/420689824.
// Can be disabled as a kill switch if needed.
BASE_FEATURE(kSerialSplitDtrAndRts, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // !BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
BASE_FEATURE(kHidReportRequestExactLength, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_APPLE) && BUILDFLAG(USE_BLINK)
// Controls whether to use the ellipsoidal altitude from Core Location
// instead of the default altitude attribute.
BASE_FEATURE(kEllipsoidalAltitude, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_APPLE) && BUILDFLAG(USE_BLINK)

}  // namespace features
