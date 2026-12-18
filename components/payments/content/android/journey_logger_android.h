// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAYMENTS_CONTENT_ANDROID_JOURNEY_LOGGER_ANDROID_H_
#define COMPONENTS_PAYMENTS_CONTENT_ANDROID_JOURNEY_LOGGER_ANDROID_H_

#include "components/payments/core/journey_logger.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "third_party/jni_zero/jni_zero.h"

namespace payments {

// Forwarding calls to payments::JourneyLogger.
class JourneyLoggerAndroid {
 public:
  explicit JourneyLoggerAndroid(ukm::SourceId source_id);

  JourneyLoggerAndroid(const JourneyLoggerAndroid&) = delete;
  JourneyLoggerAndroid& operator=(const JourneyLoggerAndroid&) = delete;

  ~JourneyLoggerAndroid();

  // Message from Java to destroy this object.
  void Destroy(JNIEnv* env);

  void SetNumberOfSuggestionsShown(JNIEnv* env,
                                   int32_t jsection,
                                   int32_t jnumber,
                                   bool jhas_complete_suggestion);
  void SetOptOutOffered(JNIEnv* env);
  void SetActivationlessShow(JNIEnv* env);
  void SetSkippedShow(JNIEnv* env);
  void SetShown(JNIEnv* env);
  void SetPayClicked(JNIEnv* env);
  void SetCanMakePaymentCalled(JNIEnv* env);
  void SetHasEnrolledInstrumentCalled(JNIEnv* env);
  void SetInitiatedInCrossSiteIframe(JNIEnv* env);
  void SetSelectedMethod(JNIEnv* env, int32_t jPaymentMethodCategory);
  void SetRequestedInformation(JNIEnv* env,
                               bool requested_shipping,
                               bool requested_email,
                               bool requested_phone,
                               bool requested_name);
  void SetRequestedPaymentMethods(JNIEnv* env,
                                  jni_zero::JavaRef<jintArray> jmethods);
  void SetCompleted(JNIEnv* env);
  void SetAborted(JNIEnv* env, int32_t jreason);
  void SetNotShown(JNIEnv* env, int32_t jreason);
  void RecordCheckoutStep(JNIEnv* env, int32_t jstep);
  void SetPaymentAppUkmSourceId(JNIEnv* env, ukm::SourceId source_id);

 private:
  JourneyLogger journey_logger_;
};

}  // namespace payments

#endif  // COMPONENTS_PAYMENTS_CONTENT_ANDROID_JOURNEY_LOGGER_ANDROID_H_
