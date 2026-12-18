// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_POLICY_MODEL_REPORTING_REPORTING_DELEGATE_FACTORY_IOS_H_
#define IOS_CHROME_BROWSER_POLICY_MODEL_REPORTING_REPORTING_DELEGATE_FACTORY_IOS_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "components/enterprise/browser/reporting/browser_report_generator.h"
#include "components/enterprise/browser/reporting/profile_report_generator.h"
#include "components/enterprise/browser/reporting/real_time_report_controller.h"
#include "components/enterprise/browser/reporting/real_time_report_generator.h"
#include "components/enterprise/browser/reporting/report_generator.h"
#include "components/enterprise/browser/reporting/report_scheduler.h"
#include "components/enterprise/browser/reporting/reporting_delegate_factory.h"

class ProfileIOS;

namespace enterprise_reporting {

// iOS implementation of the reporting delegate factory. Creates iOS-specific
// delegates for the enterprise reporting classes.
class ReportingDelegateFactoryIOS : public ReportingDelegateFactory {
 public:
  // If `profile` is non-null, `GetReportSchedulerDelegate()` creates a
  // profile-level delegate; otherwise it creates a browser-level delegate.
  explicit ReportingDelegateFactoryIOS(ProfileIOS* profile = nullptr);
  ReportingDelegateFactoryIOS(const ReportingDelegateFactoryIOS&) = delete;
  ReportingDelegateFactoryIOS& operator=(const ReportingDelegateFactoryIOS&) =
      delete;
  ~ReportingDelegateFactoryIOS() override;

  std::unique_ptr<BrowserReportGenerator::Delegate>
  GetBrowserReportGeneratorDelegate() const override;

  std::unique_ptr<ProfileReportGenerator::Delegate>
  GetProfileReportGeneratorDelegate() const override;

  std::unique_ptr<ReportGenerator::Delegate> GetReportGeneratorDelegate()
      const override;

  std::unique_ptr<ReportScheduler::Delegate> GetReportSchedulerDelegate()
      const override;

  std::unique_ptr<ReportScheduler::Delegate> GetReportSchedulerDelegate(
      ProfileIOS* profile) const;

  std::unique_ptr<RealTimeReportGenerator::Delegate>
  GetRealTimeReportGeneratorDelegate() const override;

  std::unique_ptr<RealTimeReportController::Delegate>
  GetRealTimeReportControllerDelegate() const override;

 private:
  // `profile_` is null for browser-level reporting.
  raw_ptr<ProfileIOS> profile_ = nullptr;
};

}  // namespace enterprise_reporting

#endif  // IOS_CHROME_BROWSER_POLICY_MODEL_REPORTING_REPORTING_DELEGATE_FACTORY_IOS_H_
