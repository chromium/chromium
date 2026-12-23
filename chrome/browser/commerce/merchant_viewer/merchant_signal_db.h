// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_COMMERCE_MERCHANT_VIEWER_MERCHANT_SIGNAL_DB_H_
#define CHROME_BROWSER_COMMERCE_MERCHANT_VIEWER_MERCHANT_SIGNAL_DB_H_

#include "base/memory/raw_ptr.h"
#include "base/memory/self_deleting.h"
#include "chrome/browser/commerce/merchant_viewer/android/jni_headers/MerchantTrustSignalsEventStorage_shared_jni.h"
#include "components/commerce/core/proto/merchant_signal_db_content.pb.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/leveldb_proto/public/proto_database.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace merchant_signal_db {
class MerchantSignalContentProto;
}  // namespace merchant_signal_db

template <typename T>
class SessionProtoDB;

class MerchantSignalDB : public base::SelfDeleting {
 public:
  MerchantSignalDB(content::BrowserContext* browser_context,
                   base::SelfDeletingPassKey key);
  MerchantSignalDB(const MerchantSignalDB&) = delete;
  MerchantSignalDB& operator=(const MerchantSignalDB&) = delete;

  // Save signal for key.
  void Save(const std::string& key,
            const int64_t jtimestamp,
            jni_zero::JavaRef<JRunnable> jcallback);

  // Load signal corresponding to key.
  void Load(const std::string& key,
            jni_zero::JavaRef<JCallback<JMerchantTrustSignalsEvent>> jcallback);

  // Load signal whose keys have specific prefix.
  void LoadWithPrefix(
      const std::string& prefix,
      jni_zero::JavaRef<JCallback<JList<JMerchantTrustSignalsEvent>>>
          jcallback);

  // Delete entry corresponding to key.
  void Delete(const std::string& key, jni_zero::JavaRef<JRunnable> jcallback);

  // Delete all entries in the database.
  void DeleteAll(jni_zero::JavaRef<JRunnable> jcallback);

  // Destroys this object.
  void Destroy();

 private:
  ~MerchantSignalDB();

  raw_ptr<SessionProtoDB<merchant_signal_db::MerchantSignalContentProto>>
      proto_db_;
};

#endif  // CHROME_BROWSER_COMMERCE_MERCHANT_VIEWER_MERCHANT_SIGNAL_DB_H_
