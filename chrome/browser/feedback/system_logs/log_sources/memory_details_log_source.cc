// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/feedback/system_logs/log_sources/memory_details_log_source.h"

#include "chrome/browser/memory_details.h"
#include "components/feedback/feedback_report.h"
#include "content/public/browser/browser_thread.h"

namespace system_logs {

// Reads Chrome memory usage.
class SystemLogsMemoryHandler : public MemoryDetails {
 public:
  SystemLogsMemoryHandler(TabInfo tab_info, SysLogsSourceCallback callback)
      : tab_info_(tab_info), callback_(std::move(callback)) {}

  SystemLogsMemoryHandler(const SystemLogsMemoryHandler&) = delete;
  SystemLogsMemoryHandler& operator=(const SystemLogsMemoryHandler&) = delete;

  // Sends the data to the callback.
  // MemoryDetails override.
  void OnDetailsAvailable() override {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);

    auto response = std::make_unique<SystemLogsResponse>();
    (*response)["mem_usage"] = ToLogString(TabInfo::kNone);
    (*response)[feedback::FeedbackReport::kMemUsageWithTabInfoKey] =
        ToLogString(tab_info_);
    CHECK(!callback_.is_null(), base::NotFatalUntil::M161);
    std::move(callback_).Run(std::move(response));
  }

 private:
  ~SystemLogsMemoryHandler() override = default;
  const TabInfo tab_info_;
  SysLogsSourceCallback callback_;
};

MemoryDetailsLogSource::MemoryDetailsLogSource(MemoryDetails::TabInfo tab_info)
    : SystemLogsSource("MemoryDetails"), tab_info_(tab_info) {}

MemoryDetailsLogSource::~MemoryDetailsLogSource() = default;

void MemoryDetailsLogSource::Fetch(SysLogsSourceCallback callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  CHECK(!callback.is_null(), base::NotFatalUntil::M161);

  scoped_refptr<SystemLogsMemoryHandler> handler(
      new SystemLogsMemoryHandler(tab_info_, std::move(callback)));
  handler->StartFetch();
}

}  // namespace system_logs
