// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webshare/safe_browsing_request.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_runner.h"
#include "base/task/task_traits.h"
#include "base/timer/timer.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/safe_browsing/db/v5_get_hash_protocol_manager_factory.h"
#include "chrome/browser/safe_browsing/safe_browsing_service.h"
#include "components/safe_browsing/core/browser/db/database_manager.h"
#include "components/safe_browsing/core/browser/db/v5_get_hash_protocol_manager.h"
#include "components/safe_browsing/core/common/features.h"
#include "content/public/browser/browser_thread.h"
#include "url/gurl.h"

namespace {

// The maximum amount of time to wait for the Safe Browsing response.
constexpr base::TimeDelta kSafeBrowsingCheckTimeout = base::Seconds(2);

base::WeakPtr<safe_browsing::V5GetHashProtocolManager> GetV5ManagerForContext(
    content::BrowserContext* browser_context) {
  auto* v5_manager = browser_context
                         ? safe_browsing::V5GetHashProtocolManagerFactory::
                               GetForBrowserContext(browser_context)
                         : nullptr;
  return v5_manager ? v5_manager->GetWeakPtr() : nullptr;
}

}  // namespace

// SafeBrowsingRequest::SafeBrowsingClient --------------------------

class SafeBrowsingRequest::SafeBrowsingClient
    : public safe_browsing::SafeBrowsingDatabaseManager::Client {
 public:
  SafeBrowsingClient(
      base::PassKey<safe_browsing::SafeBrowsingDatabaseManager::Client>
          pass_key,
      scoped_refptr<safe_browsing::SafeBrowsingDatabaseManager>
          database_manager,
      base::WeakPtr<safe_browsing::V5GetHashProtocolManager>
          v5_get_hash_protocol_manager,
      base::WeakPtr<SafeBrowsingRequest> handler,
      scoped_refptr<base::TaskRunner> handler_task_runner)
      : safe_browsing::SafeBrowsingDatabaseManager::Client(std::move(pass_key)),
        database_manager_(database_manager),
        v5_get_hash_protocol_manager_(v5_get_hash_protocol_manager),
        handler_(handler),
        handler_task_runner_(handler_task_runner) {}

  ~SafeBrowsingClient() override {
    if (timeout_.IsRunning())
      database_manager_->CancelCheck(this);
  }

  base::WeakPtr<safe_browsing::V5GetHashProtocolManager>
  GetV5GetHashProtocolManager() override {
    return v5_get_hash_protocol_manager_;
  }

  void CheckUrl(const GURL& url) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

    // Start the timer before the call to CheckDownloadUrl(), as it may
    // call back into CheckDownloadUrl() synchronously.
    timeout_.Start(FROM_HERE, kSafeBrowsingCheckTimeout, this,
                   &SafeBrowsingClient::OnTimeout);

    if (database_manager_->CheckDownloadUrl({url}, this)) {
      timeout_.Stop();
      LogCheckResult(SafeBrowsingRequest::CheckResult::kSafe);
      SendResultToHandler(/*is_url_safe=*/true);
    }
  }

 private:
  SafeBrowsingClient(const SafeBrowsingClient&) = delete;
  SafeBrowsingClient& operator=(const SafeBrowsingClient&) = delete;

  void OnTimeout() {
    database_manager_->CancelCheck(this);
    LogCheckResult(SafeBrowsingRequest::CheckResult::kTimeout);
    SendResultToHandler(/*is_url_safe=*/true);
  }

  void SendResultToHandler(bool is_url_safe) {
    handler_task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&SafeBrowsingRequest::OnResultReceived,
                                  handler_, is_url_safe));
  }

  // SafeBrowsingDatabaseManager::Client:
  void OnCheckDownloadUrlResult(
      const std::vector<GURL>& url_chain,
      safe_browsing::SBThreatType threat_type) override {
    timeout_.Stop();
    bool is_url_safe =
        threat_type == safe_browsing::SBThreatType::SB_THREAT_TYPE_SAFE;
    LogCheckResult(is_url_safe ? SafeBrowsingRequest::CheckResult::kSafe
                               : SafeBrowsingRequest::CheckResult::kUnsafe);
    SendResultToHandler(is_url_safe);
  }

  void LogCheckResult(SafeBrowsingRequest::CheckResult result) {
    base::UmaHistogramEnumeration("WebShare.SafeBrowsingCheck.Result", result);
  }

  base::OneShotTimer timeout_;
  scoped_refptr<safe_browsing::SafeBrowsingDatabaseManager> database_manager_;
  base::WeakPtr<safe_browsing::V5GetHashProtocolManager>
      v5_get_hash_protocol_manager_;
  base::WeakPtr<SafeBrowsingRequest> handler_;
  scoped_refptr<base::TaskRunner> handler_task_runner_;
};

// SafeBrowsingRequest ----------------------------------------------

SafeBrowsingRequest::SafeBrowsingRequest(
    scoped_refptr<safe_browsing::SafeBrowsingDatabaseManager> database_manager,
    base::WeakPtr<safe_browsing::V5GetHashProtocolManager>
        v5_get_hash_protocol_manager,
    const GURL& url,
    base::OnceCallback<void(bool)> callback)
    : callback_(std::move(callback)) {
  client_ = std::make_unique<SafeBrowsingClient>(
      safe_browsing::SafeBrowsingDatabaseManager::Client::GetPassKey(),
      database_manager, v5_get_hash_protocol_manager,
      weak_factory_.GetWeakPtr(),
      base::SequencedTaskRunner::GetCurrentDefault());
  client_->CheckUrl(url);
}

SafeBrowsingRequest::SafeBrowsingRequest(
    content::BrowserContext* browser_context,
    const GURL& url,
    base::OnceCallback<void(bool)> callback)
    : SafeBrowsingRequest(
          g_browser_process->safe_browsing_service()->database_manager(),
          GetV5ManagerForContext(browser_context),
          url,
          std::move(callback)) {}

SafeBrowsingRequest::~SafeBrowsingRequest() = default;

void SafeBrowsingRequest::OnResultReceived(bool is_url_safe) {
  CHECK(callback_, base::NotFatalUntil::M162);
  std::move(callback_).Run(is_url_safe);
}
