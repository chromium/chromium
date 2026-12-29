// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DEVICE_REAUTH_CHROME_DEVICE_AUTHENTICATOR_FACTORY_H_
#define CHROME_BROWSER_DEVICE_REAUTH_CHROME_DEVICE_AUTHENTICATOR_FACTORY_H_

#include "base/no_destructor.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"
#include "ui/gfx/native_ui_types.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/device_reauth/android/jni_headers/DeviceAuthenticatorBridge_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"
#endif

class Profile;

namespace content {
class BrowserContext;
}

namespace device_reauth {
class DeviceAuthAvailabilityChecker;
class DeviceAuthenticator;
class DeviceAuthParams;
}  // namespace device_reauth

// Implementation for every OS will be in the same file, as the only thing
// different will be the way of creating a `DeviceAuthenticator` object, and
// that part will be hidden behind a BUILDFLAG.
class ChromeDeviceAuthenticatorFactory : public ProfileKeyedServiceFactory {
 public:
  ChromeDeviceAuthenticatorFactory(
      const ChromeDeviceAuthenticatorFactory& other) = delete;
  ChromeDeviceAuthenticatorFactory& operator=(
      const ChromeDeviceAuthenticatorFactory&) = delete;

  static ChromeDeviceAuthenticatorFactory* GetInstance();

  // Create an instance of the `DeviceAuthAvailabilityChecker`.
  static std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker>
  CreateAvailabilityChecker();

  // Create an instance of the `DeviceAuthenticator`. Trying to use this
  // API on platforms that do not provide an implementation will result in a
  // link error.
  static std::unique_ptr<device_reauth::DeviceAuthenticator> GetForProfile(
      Profile* profile,
      const gfx::NativeWindow window,
      const device_reauth::DeviceAuthParams& params);

#if BUILDFLAG(IS_ANDROID)
  // Create an instance of the `DeviceAuthenticator`. Trying to use this
  // API on platforms that do not provide an implementation will result in a
  // link error.
  static std::unique_ptr<device_reauth::DeviceAuthenticator> GetForProfile(
      Profile* profile,
      jni_zero::JavaRef<JFragmentActivity> activity,
      const device_reauth::DeviceAuthParams& params);
#else
  static std::unique_ptr<device_reauth::DeviceAuthenticator> GetForProfile(
      Profile* profile,
      const device_reauth::DeviceAuthParams& params);
#endif

 private:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;

  friend class base::NoDestructor<ChromeDeviceAuthenticatorFactory>;

  ChromeDeviceAuthenticatorFactory();

  ~ChromeDeviceAuthenticatorFactory() override;
};

#endif  // CHROME_BROWSER_DEVICE_REAUTH_CHROME_DEVICE_AUTHENTICATOR_FACTORY_H_
