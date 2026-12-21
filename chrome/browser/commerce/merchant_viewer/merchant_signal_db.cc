// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/commerce/merchant_viewer/merchant_signal_db.h"

#include "base/android/callback_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/containers/fixed_flat_map.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/self_deleting.h"
#include "chrome/browser/persisted_state_db/session_proto_db_factory.h"
#include "components/commerce/core/proto/merchant_signal_db_content.pb.h"
#include "content/public/browser/android/browser_context_handle.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/commerce/merchant_viewer/android/jni_headers/MerchantTrustSignalsEventStorage_jni.h"
#include "chrome/browser/commerce/merchant_viewer/android/jni_headers/MerchantTrustSignalsEvent_jni.h"

namespace {

using MerchantSignalProto = merchant_signal_db::MerchantSignalContentProto;
using MerchantSignals =
    std::vector<SessionProtoDB<MerchantSignalProto>::KeyAndValue>;

void OnLoadCallbackSingleEntry(
    jni_zero::JavaRef<JCallback<JMerchantTrustSignalsEvent>> jcallback,
    bool success,
    MerchantSignals data) {
  DCHECK(success) << "There was an error loading from MerchantSignalDB";
  if (data.size() == 0) {
    base::android::RunObjectCallbackAndroid(jcallback, nullptr);
    return;
  }
  CHECK(data.size() == 1, base::NotFatalUntil::M161);
  MerchantSignalProto proto = std::move(data.at(0).second);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JMerchantTrustSignalsEvent> signal =
      Java_MerchantTrustSignalsEvent_Constructor(
          env, proto.key() /*key*/,
          proto.trust_signals_message_displayed_timestamp() /*timestamp*/);
  base::android::RunObjectCallbackAndroid(jcallback, signal);
}

void OnLoadCallbackMultipleEntry(
    jni_zero::JavaRef<JCallback<JList<JMerchantTrustSignalsEvent>>> jcallback,
    bool success,
    MerchantSignals data) {
  DCHECK(success) << "There was an error loading from MerchantSignalDB";
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JList<JMerchantTrustSignalsEvent>> jlist =
      Java_MerchantTrustSignalsEvent_createEventList(env);
  for (SessionProtoDB<MerchantSignalProto>::KeyAndValue& kv : data) {
    MerchantSignalProto proto = std::move(kv.second);
    Java_MerchantTrustSignalsEvent_createEventAndAddToList(
        env, jlist, proto.key() /*key*/,
        proto.trust_signals_message_displayed_timestamp() /*timestamp*/);
  }
  base::android::RunObjectCallbackAndroid(jcallback, jlist);
}

void OnUpdateCallback(jni_zero::JavaRef<JRunnable> joncomplete_for_testing,
                      bool success) {
  DCHECK(success) << "There was an error modifying MerchantSignalDB";
  if (joncomplete_for_testing)
    jni_zero::RunRunnable(joncomplete_for_testing);
}
}  // namespace

MerchantSignalDB::MerchantSignalDB(content::BrowserContext* browser_context,
                                   base::SelfDeletingPassKey key)
    : base::SelfDeleting(key),
      proto_db_(SessionProtoDBFactory<MerchantSignalProto>::GetInstance()
                    ->GetForProfile(browser_context)) {}
MerchantSignalDB::~MerchantSignalDB() = default;

void MerchantSignalDB::Save(JNIEnv* env,
                            const std::string& key,
                            const int64_t jtimestamp,
                            jni_zero::JavaRef<jobject> jcallback) {
  MerchantSignalProto proto;
  proto.set_key(key);
  proto.set_trust_signals_message_displayed_timestamp(jtimestamp);
  proto_db_->InsertContent(
      key, proto,
      base::BindOnce(&OnUpdateCallback,
                     jni_zero::ScopedJavaGlobalRef<JRunnable>(jcallback)));
}

void MerchantSignalDB::Load(JNIEnv* env,
                            const std::string& key,
                            jni_zero::JavaRef<jobject> jcallback) {
  proto_db_->LoadOneEntry(
      key,
      base::BindOnce(
          &OnLoadCallbackSingleEntry,
          jni_zero::ScopedJavaGlobalRef<JCallback<JMerchantTrustSignalsEvent>>(
              jcallback)));
}

void MerchantSignalDB::LoadWithPrefix(JNIEnv* env,
                                      const std::string& prefix,
                                      jni_zero::JavaRef<jobject> jcallback) {
  proto_db_->LoadContentWithPrefix(
      prefix, base::BindOnce(&OnLoadCallbackMultipleEntry,
                             jni_zero::ScopedJavaGlobalRef<
                                 JCallback<JList<JMerchantTrustSignalsEvent>>>(
                                 jcallback)));
}

void MerchantSignalDB::Delete(
    JNIEnv* env,
    const std::string& key,
    jni_zero::JavaRef<jobject> joncomplete_for_testing) {
  proto_db_->DeleteOneEntry(
      key, base::BindOnce(&OnUpdateCallback,
                          jni_zero::ScopedJavaGlobalRef<JRunnable>(
                              joncomplete_for_testing)));
}

void MerchantSignalDB::DeleteAll(
    JNIEnv* env,
    jni_zero::JavaRef<jobject> joncomplete_for_testing) {
  proto_db_->DeleteAllContent(base::BindOnce(
      &OnUpdateCallback,
      jni_zero::ScopedJavaGlobalRef<JRunnable>(joncomplete_for_testing)));
}

void MerchantSignalDB::Destroy(JNIEnv* env) {
  delete this;
}

static void JNI_MerchantTrustSignalsEventStorage_Init(
    JNIEnv* env,
    jni_zero::JavaRef<jobject> obj,
    jni_zero::JavaRef<JBrowserContextHandle> jprofile) {
  Java_MerchantTrustSignalsEventStorage_setNativePtr(
      env, obj,
      reinterpret_cast<intptr_t>(base::MakeSelfDeleting<MerchantSignalDB>(
          content::BrowserContextFromJavaHandle(jprofile))));
}

DEFINE_JNI(MerchantTrustSignalsEventStorage)
DEFINE_JNI(MerchantTrustSignalsEvent)
