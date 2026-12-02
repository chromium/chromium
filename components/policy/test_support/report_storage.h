// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_POLICY_TEST_SUPPORT_REPORT_STORAGE_H_
#define COMPONENTS_POLICY_TEST_SUPPORT_REPORT_STORAGE_H_

#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "components/enterprise/common/proto/upload_request_response.pb.h"
#include "components/policy/proto/device_management_backend.pb.h"

namespace policy {

// Thread-safe storage for Chrome browser/profile reports and realtime security
// event reports received by the test server.
class ReportStorage {
 public:
  template <typename Report>
  struct ReportEntry {
    std::string device_id;
    Report report;
    base::Time timestamp;
    // The textproto file of the report on disk. Empty if there is no file.
    base::FilePath file_path;
  };
  using BrowserReportEntry =
      ReportEntry<enterprise_management::ChromeDesktopReportRequest>;
  using ProfileReportEntry =
      ReportEntry<enterprise_management::ChromeProfileReportRequest>;
  struct RealtimeEventEntry {
    ::chrome::cros::reporting::proto::Event event;
    // The textproto file of the event on disk. Empty if there is no file.
    base::FilePath file_path;
  };
  struct RealtimeReportEntry {
    ::chrome::cros::reporting::proto::UploadEventsRequest request;
    // Parallel to `request.events()`. Empty if there is no file.
    std::vector<base::FilePath> event_file_paths;
  };

  ReportStorage();
  ReportStorage(const ReportStorage&) = delete;
  ReportStorage& operator=(const ReportStorage&) = delete;
  ~ReportStorage();

  void AddBrowserReport(
      std::string device_id,
      enterprise_management::ChromeDesktopReportRequest report,
      base::Time timestamp = base::Time::Now(),
      base::FilePath file_path = base::FilePath());
  std::vector<BrowserReportEntry> GetBrowserReports() const;
  void SetBrowserReportPath(size_t index, base::FilePath file_path);
  int GetBrowserReportCount() const;

  void AddProfileReport(
      std::string device_id,
      enterprise_management::ChromeProfileReportRequest report,
      base::Time timestamp = base::Time::Now(),
      base::FilePath file_path = base::FilePath());
  std::vector<ProfileReportEntry> GetProfileReports() const;
  void SetProfileReportPath(size_t index, base::FilePath file_path);
  int GetProfileReportCount() const;

  // `file_path` applies to each event of `request`.
  void AddRealtimeEvents(
      const ::chrome::cros::reporting::proto::UploadEventsRequest& request,
      base::FilePath file_path = base::FilePath());
  std::vector<::chrome::cros::reporting::proto::UploadEventsRequest>
  GetRealtimeReports() const;
  std::vector<::chrome::cros::reporting::proto::Event> GetRealtimeEvents()
      const;
  std::vector<RealtimeEventEntry> GetRealtimeEventEntries() const;
  void SetRealtimeReportEventPaths(size_t index,
                                   std::vector<base::FilePath> file_paths);
  int GetRealtimeReportCount() const;

  // Returns the path of the stored report or event file whose base name matches
  // `filename`, or an empty path if none matches.
  base::FilePath FindReportFile(std::string_view filename) const;

 private:
  mutable base::Lock lock_;
  std::vector<BrowserReportEntry> browser_reports_ GUARDED_BY(lock_);
  std::vector<ProfileReportEntry> profile_reports_ GUARDED_BY(lock_);
  std::vector<RealtimeReportEntry> realtime_reports_ GUARDED_BY(lock_);
};

}  // namespace policy

#endif  // COMPONENTS_POLICY_TEST_SUPPORT_REPORT_STORAGE_H_
