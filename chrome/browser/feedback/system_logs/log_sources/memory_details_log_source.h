// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_FEEDBACK_SYSTEM_LOGS_LOG_SOURCES_MEMORY_DETAILS_LOG_SOURCE_H_
#define CHROME_BROWSER_FEEDBACK_SYSTEM_LOGS_LOG_SOURCES_MEMORY_DETAILS_LOG_SOURCE_H_

#include "chrome/browser/memory_details.h"
#include "components/feedback/system_logs/system_logs_source.h"

namespace system_logs {

// Fetches memory usage details.
class MemoryDetailsLogSource : public SystemLogsSource {
 public:
  // `tab_info` controls what the "mem_usage_with_title" entry includes about
  // the pages in each renderer process.
  explicit MemoryDetailsLogSource(
      MemoryDetails::TabInfo tab_info = MemoryDetails::TabInfo::kTitles);

  MemoryDetailsLogSource(const MemoryDetailsLogSource&) = delete;
  MemoryDetailsLogSource& operator=(const MemoryDetailsLogSource&) = delete;

  ~MemoryDetailsLogSource() override;

  // SystemLogsSource override.
  void Fetch(SysLogsSourceCallback request) override;

 private:
  const MemoryDetails::TabInfo tab_info_;
};

}  // namespace system_logs

#endif  // CHROME_BROWSER_FEEDBACK_SYSTEM_LOGS_LOG_SOURCES_MEMORY_DETAILS_LOG_SOURCE_H_
