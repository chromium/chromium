// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>

#include "base/check_op.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile_metrics.h"
#include "components/signin/public/base/signin_deep_link_metrics.h"
#include "components/signin/public/base/signin_metrics.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/signin/services/android/jni_headers/SigninMetricsUtils_jni.h"

static void JNI_SigninMetricsUtils_LogSigninUserActionForAccessPoint(
    JNIEnv* env,
    int32_t access_point) {
  signin_metrics::RecordSigninUserActionForAccessPoint(
      static_cast<signin_metrics::AccessPoint>(access_point));
}

static void JNI_SigninMetricsUtils_LogAccountConsistencyPromoAction(
    JNIEnv* env,
    int32_t consistency_promo_action,
    int32_t access_point) {
  CHECK_GE(consistency_promo_action, 0);
  CHECK_LE(consistency_promo_action,
           static_cast<int>(
               signin_metrics::AccountConsistencyPromoAction::kMaxValue));
  CHECK_GE(access_point, 0);
  CHECK_LE(access_point,
           static_cast<int>(signin_metrics::AccessPoint::kMaxValue));
  signin_metrics::RecordConsistencyPromoUserAction(
      static_cast<signin_metrics::AccountConsistencyPromoAction>(
          consistency_promo_action),
      static_cast<signin_metrics::AccessPoint>(access_point));
}

static void JNI_SigninMetricsUtils_LogSigninOffered(JNIEnv* env,
                                                    int32_t signin_promo_action,
                                                    int32_t access_point) {
  CHECK_GE(signin_promo_action, 0);
  CHECK_LE(signin_promo_action,
           static_cast<int>(signin_metrics::PromoAction::kMaxValue));
  CHECK_GE(access_point, 0);
  CHECK_LE(access_point,
           static_cast<int>(signin_metrics::AccessPoint::kMaxValue));
  signin_metrics::LogSignInOffered(
      static_cast<signin_metrics::AccessPoint>(access_point),
      static_cast<signin_metrics::PromoAction>(signin_promo_action));
}

static void JNI_SigninMetricsUtils_RecordCrossDeviceInitialState(
    JNIEnv* env,
    int32_t entry_point,
    int32_t state) {
  CHECK_GE(entry_point, 0);
  CHECK_LE(entry_point,
           static_cast<int>(signin::ExternalEntryPoint::kMaxValue));
  CHECK_GE(state, 0);
  CHECK_LE(state, static_cast<int>(
                      signin_metrics::CrossDeviceInitialState::kMaxValue));
  signin_metrics::RecordInitialState(
      static_cast<signin::ExternalEntryPoint>(entry_point),
      static_cast<signin_metrics::CrossDeviceInitialState>(state));
}

static void JNI_SigninMetricsUtils_LogSigninFunnelEvent(JNIEnv* env,
                                                        int32_t access_point,
                                                        int32_t event) {
  CHECK_GE(access_point, 0);
  CHECK_LE(access_point,
           static_cast<int>(signin_metrics::AccessPoint::kMaxValue));
  CHECK_GE(event, 0);
  CHECK_LE(event,
           static_cast<int>(signin_metrics::SigninFunnelEvent::kMaxValue));
  signin_metrics::LogSigninFunnelEvent(
      static_cast<signin_metrics::AccessPoint>(access_point),
      static_cast<signin_metrics::SigninFunnelEvent>(event));
}

static void JNI_SigninMetricsUtils_RecordWebSigninLoadingDialogStatus(
    JNIEnv* env,
    int32_t status) {
  CHECK_GE(status, 0);
  CHECK_LE(status,
           static_cast<int>(
               signin_metrics::WebSigninLoadingDialogStatus::kMaxValue));
  signin_metrics::RecordWebSigninLoadingDialogStatus(
      static_cast<signin_metrics::WebSigninLoadingDialogStatus>(status));
}

static void JNI_SigninMetricsUtils_RecordWebSigninWaitOutcome(JNIEnv* env,
                                                              int32_t outcome) {
  CHECK_GE(outcome, 0);
  CHECK_LE(outcome,
           static_cast<int>(signin_metrics::WebSigninWaitOutcome::kMaxValue));
  signin_metrics::RecordWebSigninWaitOutcome(
      static_cast<signin_metrics::WebSigninWaitOutcome>(outcome));
}

static void JNI_SigninMetricsUtils_RecordWebSigninLoadingDuration(
    JNIEnv* env,
    int32_t result,
    int64_t duration_ms) {
  CHECK_GE(result, 0);
  CHECK_LE(result,
           static_cast<int>(
               signin_metrics::WebSigninLoadingDurationResult::kMaxValue));
  signin_metrics::RecordWebSigninLoadingDuration(
      static_cast<signin_metrics::WebSigninLoadingDurationResult>(result),
      base::Milliseconds(duration_ms));
}

DEFINE_JNI(SigninMetricsUtils)
