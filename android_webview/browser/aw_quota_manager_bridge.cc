// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_quota_manager_bridge.h"

#include <stdint.h>

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "android_webview/browser/aw_browser_context.h"
#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/concurrent_callbacks.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/numerics/clamped_math.h"
#include "base/numerics/safe_conversions.h"
#include "base/scoped_observation.h"
#include "base/task/bind_post_task.h"
#include "base/time/time.h"
#include "components/browsing_data/content/browsing_data_model.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/browsing_data_filter_builder.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/storage_partition.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "storage/browser/quota/quota_manager_impl.h"
#include "storage/browser/quota/quota_manager_proxy.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"
#include "url/origin.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "android_webview/browser_jni_headers/AwQuotaManagerBridge_jni.h"

using content::BrowserThread;
using content::StoragePartition;

namespace android_webview {

namespace {

// Data removal mask for complete data removal.
constexpr content::BrowsingDataRemover::DataType kDataRemovalMask =
    content::BrowsingDataRemover::DATA_TYPE_ON_STORAGE_PARTITION |
    content::BrowsingDataRemover::DATA_TYPE_MEDIA_LICENSES;

// Origin type mask for complete data removal.
constexpr content::BrowsingDataRemover::OriginType
    kDataRemovalOriginProtectionTypes =
        content::BrowsingDataRemover::ORIGIN_TYPE_PROTECTED_WEB |
        content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB;

struct OriginUsageAndQuota {
  std::string origin;
  int64_t usage;
  int64_t quota;
};

using GetOriginsResultCallback =
    base::OnceCallback<void(std::vector<std::optional<OriginUsageAndQuota>>)>;

// This object manages its own lifetime. It deletes itself once the callback has
// been invoked.
class DeleteDataObserver : public content::BrowsingDataRemover::Observer {
 public:
  DeleteDataObserver(content::BrowsingDataRemover* data_remover,
                     base::OnceCallback<void(bool)> callback)
      : observation_(this), callback_(std::move(callback)) {
    observation_.Observe(data_remover);
  }
  ~DeleteDataObserver() override = default;

  void OnBrowsingDataRemoverDone(uint64_t failed_data_types) override {
    bool success = failed_data_types == 0;
    // Post handling of callback to UI thread to avoid any long-running tasks
    // from blocking or modifications of the data_remover_ observer list from
    // interfering with iteration through observers.
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindOnce(&DeleteDataObserver::OnRemovalDone,
                                  base::Unretained(this), success));
  }

  // Callback to be executed on the UI thread after removal is done.
  // Will invoke the callback and delete itself.
  void OnRemovalDone(bool success) {
    std::move(callback_).Run(success);
    delete this;
  }

 private:
  base::ScopedObservation<content::BrowsingDataRemover,
                          content::BrowsingDataRemover::Observer>
      observation_;
  base::OnceCallback<void(bool)> callback_;
};

std::string GetRegisterableDomain(const std::string& host) {
  std::string domain = net::registry_controlled_domains::GetDomainAndRegistry(
      host, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  // The method above returns empty string for IP addresses and "localhost".
  return domain.empty() ? host : domain;
}

}  // namespace

// static
scoped_refptr<AwQuotaManagerBridge> AwQuotaManagerBridge::Create(
    AwBrowserContext* browser_context) {
  return new AwQuotaManagerBridge(browser_context);
}

AwQuotaManagerBridge::AwQuotaManagerBridge(AwBrowserContext* browser_context)
    : browser_context_(browser_context) {}

AwQuotaManagerBridge::~AwQuotaManagerBridge() = default;

StoragePartition* AwQuotaManagerBridge::GetStoragePartition() const {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  // AndroidWebview does not use per-site storage partitions.
  StoragePartition* storage_partition =
      browser_context_->GetDefaultStoragePartition();
  DCHECK(storage_partition);
  return storage_partition;
}

scoped_refptr<storage::QuotaManagerProxy>
AwQuotaManagerBridge::GetQuotaManagerProxy() const {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  scoped_refptr<storage::QuotaManagerProxy> quota_manager_proxy =
      GetStoragePartition()->GetQuotaManagerProxy();
  DCHECK(quota_manager_proxy);
  return quota_manager_proxy;
}

void AwQuotaManagerBridge::DeleteBrowsingData(
    base::OnceCallback<void(bool)> callback) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  content::BrowsingDataRemover* data_remover =
      browser_context_->GetBrowsingDataRemover();
  // DeleteDataObserver manages its own lifetime.
  DeleteDataObserver* observer =
      new DeleteDataObserver(data_remover, std::move(callback));
  data_remover->RemoveAndReply(base::Time(), base::Time::Max(),
                               kDataRemovalMask,
                               kDataRemovalOriginProtectionTypes, observer);
}

std::string AwQuotaManagerBridge::DeleteBrowsingDataForSite(
    const std::string& domain,
    base::OnceCallback<void(bool)> callback) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  std::unique_ptr<content::BrowsingDataFilterBuilder> filter_builder =
      content::BrowsingDataFilterBuilder::Create(
          content::BrowsingDataFilterBuilder::Mode::kDelete,
          content::BrowsingDataFilterBuilder::OriginMatchingMode::
              kOriginAndThirdParty);
  std::string site = GetRegisterableDomain(domain);
  filter_builder->AddRegisterableDomain(site);

  content::BrowsingDataRemover* data_remover =
      browser_context_->GetBrowsingDataRemover();
  // DeleteDataObserver manages its own lifetime.
  DeleteDataObserver* observer =
      new DeleteDataObserver(data_remover, std::move(callback));
  data_remover->RemoveWithFilterAndReply(
      base::Time(), base::Time::Max(), kDataRemovalMask,
      kDataRemovalOriginProtectionTypes, std::move(filter_builder), observer);

  return site;
}

void AwQuotaManagerBridge::DeleteBrowsingDataWithOptions(
    const std::vector<std::string>& domains,
    bool is_preserve_mode,
    int64_t start_time_millis,
    int64_t end_time_millis,
    base::OnceCallback<void(bool)> callback) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK_GE(start_time_millis, 0);
  CHECK_GT(end_time_millis, start_time_millis);

  // FromMillisecondsSinceUnixEpoch(0) returns UnixEpoch() rather than the null
  // base::Time() expected by BrowsingDataRemover for "beginning of time".
  base::Time delete_begin =
      start_time_millis == 0
          ? base::Time()
          : base::Time::FromMillisecondsSinceUnixEpoch(start_time_millis);
  // INT64_MAX saturates to base::Time::Max() via ClampedNumeric.
  base::Time delete_end =
      base::Time::FromMillisecondsSinceUnixEpoch(end_time_millis);

  content::BrowsingDataRemover* data_remover =
      browser_context_->GetBrowsingDataRemover();
  // DeleteDataObserver manages its own lifetime.
  DeleteDataObserver* observer =
      new DeleteDataObserver(data_remover, std::move(callback));

  if (domains.empty()) {
    CHECK(is_preserve_mode);
    data_remover->RemoveAndReply(delete_begin, delete_end, kDataRemovalMask,
                                 kDataRemovalOriginProtectionTypes, observer);
    return;
  }

  std::unique_ptr<content::BrowsingDataFilterBuilder> filter_builder =
      content::BrowsingDataFilterBuilder::Create(
          is_preserve_mode ? content::BrowsingDataFilterBuilder::Mode::kPreserve
                           : content::BrowsingDataFilterBuilder::Mode::kDelete,
          content::BrowsingDataFilterBuilder::OriginMatchingMode::
              kOriginAndThirdParty);
  for (const std::string& domain : domains) {
    filter_builder->AddRegisterableDomain(GetRegisterableDomain(domain));
  }

  data_remover->RemoveWithFilterAndReply(
      delete_begin, delete_end, kDataRemovalMask,
      kDataRemovalOriginProtectionTypes, std::move(filter_builder), observer);
}

void AwQuotaManagerBridge::GetBrowsingDataSites(
    base::OnceCallback<void(std::map<std::string, int64_t>)> callback) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  BrowsingDataModel::BuildFromDisk(
      browser_context_, /*delegate=*/nullptr,
      base::BindOnce(&AwQuotaManagerBridge::DidGetBrowsingDataSites,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

void AwQuotaManagerBridge::DidGetBrowsingDataSites(
    base::OnceCallback<void(std::map<std::string, int64_t>)> callback,
    std::unique_ptr<BrowsingDataModel> model) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  std::map<std::string, int64_t> site_storage_sizes;
  for (const BrowsingDataModel::BrowsingDataEntryView& entry : *model) {
    std::string host = BrowsingDataModel::GetHost(entry.data_owner.get());
    if (host.empty()) {
      continue;
    }
    std::string site = GetRegisterableDomain(host);
    site_storage_sizes[site] = base::ClampAdd(
        site_storage_sizes[site],
        base::saturated_cast<int64_t>(entry.data_details->storage_size));
  }

  std::move(callback).Run(std::move(site_storage_sizes));
}

void AwQuotaManagerBridge::DeleteAllDataFramework() {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  // (Legacy) Clear all web storage data except cookies.
  uint32_t remove_mask = StoragePartition::REMOVE_DATA_MASK_FILE_SYSTEMS |
                         StoragePartition::REMOVE_DATA_MASK_INDEXEDDB |
                         StoragePartition::REMOVE_DATA_MASK_LOCAL_STORAGE;
  GetStoragePartition()->ClearData(remove_mask, blink::StorageKey(),
                                   base::Time(), base::Time::Max(),
                                   base::DoNothing());
}

void AwQuotaManagerBridge::DeleteOriginFramework(const std::u16string& origin) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  StoragePartition* storage_partition = GetStoragePartition();
  // All (temporary) QuotaClient types.
  uint32_t remove_mask = StoragePartition::REMOVE_DATA_MASK_FILE_SYSTEMS |
                         StoragePartition::REMOVE_DATA_MASK_INDEXEDDB;
  storage_partition->ClearDataForOrigin(remove_mask, GURL(origin),
                                        base::DoNothing());
}

void AwQuotaManagerBridge::GetOrigins(OriginsCallback callback) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  GetOriginsResultCallback ui_callback = base::BindOnce(
      [](OriginsCallback callback,
         std::vector<std::optional<OriginUsageAndQuota>> results) {
        std::vector<std::string> origins;
        std::vector<int64_t> usages;
        std::vector<int64_t> quotas;
        for (std::optional<OriginUsageAndQuota>& result : results) {
          if (result) {
            origins.push_back(std::move(result->origin));
            usages.push_back(result->usage);
            quotas.push_back(result->quota);
          }
        }
        JNIEnv* env = jni_zero::AttachCurrentThread();
        std::move(callback).Run(
            AwQuotaManagerBridge_OriginsJni::New(env, origins, usages, quotas));
      },
      std::move(callback));
  GetQuotaManagerProxy()->PostTaskWithQuotaManager(base::BindOnce(
      [](GetOriginsResultCallback callback,
         base::WeakPtr<storage::QuotaManagerImpl> quota_manager) {
        if (!quota_manager) {
          std::move(callback).Run({});
          return;
        }
        quota_manager->GetAllStorageKeys(base::BindOnce(
            [](base::WeakPtr<storage::QuotaManagerImpl> quota_manager,
               GetOriginsResultCallback callback,
               const std::set<blink::StorageKey>& storage_keys) {
              base::ConcurrentCallbacks<std::optional<OriginUsageAndQuota>>
                  aggregator;
              for (const blink::StorageKey& storage_key : storage_keys) {
                quota_manager->GetUsageAndQuota(
                    storage_key,
                    base::BindOnce(
                        [](const blink::StorageKey& storage_key,
                           blink::mojom::QuotaStatusCode status, int64_t usage,
                           int64_t quota)
                            -> std::optional<OriginUsageAndQuota> {
                          if (status != blink::mojom::QuotaStatusCode::kOk) {
                            return std::nullopt;
                          }
                          return OriginUsageAndQuota{
                              storage_key.origin().GetURL().spec(), usage,
                              quota};
                        },
                        storage_key)
                        .Then(aggregator.CreateCallback()));
              }
              std::move(aggregator).Done(std::move(callback));
            },
            quota_manager, std::move(callback)));
      },
      base::BindPostTaskToCurrentDefault(std::move(ui_callback))));
}

void AwQuotaManagerBridge::GetUsageAndQuotaForOrigin(
    const std::u16string& origin,
    base::OnceCallback<void(int64_t)> callback,
    bool is_quota) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  // TODO(crbug.com/41417435): Use helper for url::Origin creation from string.
  GetQuotaManagerProxy()->GetUsageAndQuota(
      blink::StorageKey::CreateFirstParty(url::Origin::Create(GURL(origin))),
      base::BindOnce(
          [](bool is_quota, blink::mojom::QuotaStatusCode status, int64_t usage,
             int64_t quota) -> int64_t {
            return status == blink::mojom::QuotaStatusCode::kOk
                       ? (is_quota ? quota : usage)
                       : 0;
          },
          is_quota)
          .Then(std::move(callback)));
}

}  // namespace android_webview

DEFINE_JNI(AwQuotaManagerBridge)
