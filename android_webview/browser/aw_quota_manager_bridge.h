// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_AW_QUOTA_MANAGER_BRIDGE_H_
#define ANDROID_WEBVIEW_BROWSER_AW_QUOTA_MANAGER_BRIDGE_H_

#include <jni.h>
#include <stdint.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "base/android/scoped_java_ref.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"

class BrowsingDataModel;

namespace content {
class StoragePartition;
}

namespace storage {
class QuotaManagerProxy;
}  // namespace storage

namespace android_webview {

class AwBrowserContext;

// TODO(crbug.com/40184305): Change the functions in this class to reference
// StorageKey instead of Origin.
//
// This object is owned by the native AwBrowserContext, and the Java peer is
// owned by the Java AwBrowserContext.
//
// Lifetime: Profile
class AwQuotaManagerBridge
    : public base::RefCountedThreadSafe<AwQuotaManagerBridge> {
 public:
  AwQuotaManagerBridge(const AwQuotaManagerBridge&) = delete;
  AwQuotaManagerBridge& operator=(const AwQuotaManagerBridge&) = delete;

  static scoped_refptr<AwQuotaManagerBridge> Create(
      AwBrowserContext* browser_context);

  // Delete all browsing data stored by the profile this bridge is attached to.
  void DeleteBrowsingData(const base::android::JavaRef<jobject>& callback);

  // Delete all browsing data stored by the profile this bridge is attached to,
  // for the specified eTLD+1 (site). The `domain` parameter can contain a
  // subdomain. Any subdomains will be ignored, and the actual site domain used
  // for deletion is returned.
  std::string DeleteBrowsingDataForSite(
      const std::string& domain,
      const base::android::JavaRef<jobject>& callback);

  // Enumerates all sites (normalized to eTLD+1, or host when no registrable
  // domain applies) that have stored site browsing data, along with their
  // approximate on-disk storage size in bytes.
  void GetBrowsingDataSites(
      base::OnceCallback<void(std::map<std::string, int64_t>)> callback);

  // http://crbug.com/373826557 does not actually delete all data, preserved for
  // Android Framework implementation.
  void DeleteAllDataFramework();
  // http://crbug.com/373826557 does not actually delete all data, preserved for
  // Android Framework implementation.
  void DeleteOriginFramework(const std::u16string& origin);
  void GetOrigins(JNIEnv* env,
                  const base::android::JavaRef<jobject>& object,
                  const base::android::JavaRef<jobject>& callback);
  void GetUsageAndQuotaForOrigin(
      const std::u16string& origin,
      const base::android::JavaRef<jobject>& callback,
      bool is_quota);

 private:
  friend class base::RefCountedThreadSafe<AwQuotaManagerBridge>;
  explicit AwQuotaManagerBridge(AwBrowserContext* browser_context);
  ~AwQuotaManagerBridge();

  content::StoragePartition* GetStoragePartition() const;

  scoped_refptr<storage::QuotaManagerProxy> GetQuotaManagerProxy() const;

  void DidGetBrowsingDataSites(
      base::OnceCallback<void(std::map<std::string, int64_t>)> callback,
      std::unique_ptr<BrowsingDataModel> model);

  raw_ptr<AwBrowserContext> browser_context_;

  base::WeakPtrFactory<AwQuotaManagerBridge> weak_factory_{this};
};

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_AW_QUOTA_MANAGER_BRIDGE_H_
