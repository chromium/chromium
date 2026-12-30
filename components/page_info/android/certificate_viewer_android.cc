// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/android/jni_string.h"
#include "components/strings/grit/components_strings.h"
#include "ui/base/l10n/l10n_util.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/page_info/android/jni_headers/CertificateViewer_jni.h"

static std::string JNI_CertificateViewer_GetCertIssuedToText() {
  return l10n_util::GetStringUTF8(IDS_CERT_INFO_SUBJECT_GROUP);
}

static std::string JNI_CertificateViewer_GetCertInfoCommonNameText() {
  return l10n_util::GetStringUTF8(IDS_CERT_INFO_COMMON_NAME_LABEL);
}

static std::string JNI_CertificateViewer_GetCertInfoOrganizationText() {
  return l10n_util::GetStringUTF8(IDS_CERT_INFO_ORGANIZATION_LABEL);
}

static std::string JNI_CertificateViewer_GetCertInfoSerialNumberText() {
  return l10n_util::GetStringUTF8(IDS_CERT_INFO_SERIAL_NUMBER_LABEL);
}

static std::string JNI_CertificateViewer_GetCertInfoOrganizationUnitText() {
  return l10n_util::GetStringUTF8(IDS_CERT_INFO_ORGANIZATIONAL_UNIT_LABEL);
}

static std::string JNI_CertificateViewer_GetCertIssuedByText() {
  return l10n_util::GetStringUTF8(IDS_CERT_INFO_ISSUER_GROUP);
}

static std::string JNI_CertificateViewer_GetCertValidityText() {
  return l10n_util::GetStringUTF8(IDS_CERT_INFO_VALIDITY_GROUP);
}

static std::string JNI_CertificateViewer_GetCertIssuedOnText() {
  return l10n_util::GetStringUTF8(IDS_CERT_INFO_ISSUED_ON_LABEL);
}

static std::string JNI_CertificateViewer_GetCertExpiresOnText() {
  return l10n_util::GetStringUTF8(IDS_CERT_INFO_EXPIRES_ON_LABEL);
}

static std::string JNI_CertificateViewer_GetCertFingerprintsText() {
  return l10n_util::GetStringUTF8(IDS_CERT_INFO_FINGERPRINTS_GROUP);
}

static std::string JNI_CertificateViewer_GetCertSHA256FingerprintText() {
  return l10n_util::GetStringUTF8(IDS_CERT_INFO_SHA256_FINGERPRINT_LABEL);
}

static std::string JNI_CertificateViewer_GetCertSHA256SPKIFingerprintText() {
  return l10n_util::GetStringUTF8(IDS_CERT_INFO_SHA256_SPKI_FINGERPRINT_LABEL);
}

static std::string JNI_CertificateViewer_GetCertExtensionText() {
  return l10n_util::GetStringUTF8(IDS_CERT_DETAILS_EXTENSIONS);
}

static std::string JNI_CertificateViewer_GetCertSANText() {
  return l10n_util::GetStringUTF8(IDS_CERT_X509_SUBJECT_ALT_NAME);
}

DEFINE_JNI(CertificateViewer)
