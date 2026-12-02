// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/test_support/report_storage.h"

#include <utility>

#include "base/check_op.h"

namespace policy {

namespace {

template <typename Entry>
const base::FilePath* FindFileIn(const std::vector<Entry>& entries,
                                 std::string_view filename) {
  for (const auto& entry : entries) {
    if (!entry.file_path.empty() &&
        entry.file_path.BaseName().AsUTF8Unsafe() == filename) {
      return &entry.file_path;
    }
  }
  return nullptr;
}

}  // namespace

ReportStorage::ReportStorage() = default;

ReportStorage::~ReportStorage() = default;

void ReportStorage::AddBrowserReport(
    std::string device_id,
    enterprise_management::ChromeDesktopReportRequest report,
    base::Time timestamp,
    base::FilePath file_path) {
  base::AutoLock lock(lock_);
  browser_reports_.push_back({std::move(device_id), std::move(report),
                              timestamp, std::move(file_path)});
}

void ReportStorage::SetBrowserReportPath(size_t index,
                                         base::FilePath file_path) {
  base::AutoLock lock(lock_);
  CHECK_LT(index, browser_reports_.size());
  browser_reports_[index].file_path = std::move(file_path);
}

std::vector<ReportStorage::BrowserReportEntry>
ReportStorage::GetBrowserReports() const {
  base::AutoLock lock(lock_);
  return browser_reports_;
}

int ReportStorage::GetBrowserReportCount() const {
  base::AutoLock lock(lock_);
  return browser_reports_.size();
}

void ReportStorage::AddProfileReport(
    std::string device_id,
    enterprise_management::ChromeProfileReportRequest report,
    base::Time timestamp,
    base::FilePath file_path) {
  base::AutoLock lock(lock_);
  profile_reports_.push_back({std::move(device_id), std::move(report),
                              timestamp, std::move(file_path)});
}

void ReportStorage::SetProfileReportPath(size_t index,
                                         base::FilePath file_path) {
  base::AutoLock lock(lock_);
  CHECK_LT(index, profile_reports_.size());
  profile_reports_[index].file_path = std::move(file_path);
}

std::vector<ReportStorage::ProfileReportEntry>
ReportStorage::GetProfileReports() const {
  base::AutoLock lock(lock_);
  return profile_reports_;
}

int ReportStorage::GetProfileReportCount() const {
  base::AutoLock lock(lock_);
  return profile_reports_.size();
}

void ReportStorage::AddRealtimeEvents(
    const ::chrome::cros::reporting::proto::UploadEventsRequest& request,
    base::FilePath file_path) {
  base::AutoLock lock(lock_);
  std::vector<base::FilePath> event_file_paths(request.events_size(),
                                               std::move(file_path));
  realtime_reports_.push_back({request, std::move(event_file_paths)});
}

void ReportStorage::SetRealtimeReportEventPaths(
    size_t index,
    std::vector<base::FilePath> file_paths) {
  base::AutoLock lock(lock_);
  CHECK_LT(index, realtime_reports_.size());
  CHECK_EQ(file_paths.size(),
           static_cast<size_t>(realtime_reports_[index].request.events_size()));
  realtime_reports_[index].event_file_paths = std::move(file_paths);
}

std::vector<::chrome::cros::reporting::proto::UploadEventsRequest>
ReportStorage::GetRealtimeReports() const {
  base::AutoLock lock(lock_);
  std::vector<::chrome::cros::reporting::proto::UploadEventsRequest> reports;
  reports.reserve(realtime_reports_.size());
  for (const auto& entry : realtime_reports_) {
    reports.push_back(entry.request);
  }
  return reports;
}

std::vector<::chrome::cros::reporting::proto::Event>
ReportStorage::GetRealtimeEvents() const {
  base::AutoLock lock(lock_);
  std::vector<::chrome::cros::reporting::proto::Event> events;
  for (const auto& entry : realtime_reports_) {
    for (const auto& event : entry.request.events()) {
      events.push_back(event);
    }
  }
  return events;
}

std::vector<ReportStorage::RealtimeEventEntry>
ReportStorage::GetRealtimeEventEntries() const {
  base::AutoLock lock(lock_);
  std::vector<RealtimeEventEntry> entries;
  for (const auto& report_entry : realtime_reports_) {
    const auto& events = report_entry.request.events();
    for (int i = 0; i < events.size(); ++i) {
      entries.push_back({events[i], report_entry.event_file_paths[i]});
    }
  }
  return entries;
}

int ReportStorage::GetRealtimeReportCount() const {
  base::AutoLock lock(lock_);
  return realtime_reports_.size();
}

base::FilePath ReportStorage::FindReportFile(std::string_view filename) const {
  base::AutoLock lock(lock_);
  if (const auto* path = FindFileIn(browser_reports_, filename)) {
    return *path;
  }
  if (const auto* path = FindFileIn(profile_reports_, filename)) {
    return *path;
  }
  for (const auto& report_entry : realtime_reports_) {
    for (const auto& path : report_entry.event_file_paths) {
      if (!path.empty() && path.BaseName().AsUTF8Unsafe() == filename) {
        return path;
      }
    }
  }
  return base::FilePath();
}

}  // namespace policy
