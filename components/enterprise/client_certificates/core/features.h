// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_CLIENT_CERTIFICATES_CORE_FEATURES_H_
#define COMPONENTS_ENTERPRISE_CLIENT_CERTIFICATES_CORE_FEATURES_H_

#include "base/feature_list.h"
#include "build/build_config.h"

namespace client_certificates::features {

// Controls whether user client certs storage relies on prefs or LevelDB.
BASE_DECLARE_FEATURE(kManagedUserClientCertificateInPrefs);

// Return true if the managed user certificate should be stored in prefs.
bool IsManagedUserClientCertificateInPrefsEnabled();

// Controls whether the Subject Common Name (CN) of managed client certificates
// can be configured via policy, sent in certificate provisioning requests, and
// validated against the expected context identity.
BASE_DECLARE_FEATURE(kClientCertCommonNameAttribute);

// Returns true if configurable Subject Common Name (CN) provisioning and
// identity validation are enabled.
bool IsClientCertCommonNameAttributeEnabled();

// Controls whether browser-level managed client certificates are disabled in
// off-the-record (e.g. Incognito) profiles.
BASE_DECLARE_FEATURE(kDisableBrowserClientCertificatesInIncognito);

// Returns true if browser-level managed client certificates are disabled in
// off-the-record profiles.
bool AreBrowserClientCertificatesDisabledInIncognito();

#if BUILDFLAG(IS_WIN)
// Controls whether Windows TPM keys are blocked from
// being used if they are not compatible with TLS 1.3.
BASE_DECLARE_FEATURE(kWindowsTpmTls13Check);

// Return true if Windows TPM keys are blocked from
// being used if they are not compatible with TLS 1.3.
bool IsWindowsTpmTls13CheckEnabled();
#endif  // BUILDFLAG(IS_WIN)

}  // namespace client_certificates::features

#endif  // COMPONENTS_ENTERPRISE_CLIENT_CERTIFICATES_CORE_FEATURES_H_
