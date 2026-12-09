// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/activity_reporter/configurator.h"

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/version.h"
#include "base/version_info/channel.h"
#include "base/version_info/version_info.h"
#include "build/branding_buildflags.h"
#include "components/activity_reporter/constants.h"
#include "components/policy/core/common/management/platform_management_service.h"
#include "components/update_client/activity_data_service.h"
#include "components/update_client/crx_cache.h"
#include "components/update_client/network.h"
#include "components/update_client/persisted_data.h"
#include "components/update_client/protocol_handler.h"
#include "ui/base/device_form_factor.h"
#include "url/gurl.h"

namespace activity_reporter {

namespace {

constexpr int kUnknown = -2;

class ActivityService final : public update_client::ActivityDataService {
 public:
  ActivityService() = default;
  ActivityService(const ActivityService&) = delete;
  ActivityService& operator=(const ActivityService&) = delete;

  // update_client::ActivityDataService:
  void GetActiveBits(const std::vector<std::string>& ids,
                     base::OnceCallback<void(const std::set<std::string>&)>
                         callback) const override {
    // update_client calls this only with the apps in the current update check,
    // and `ActivityReporterImpl` starts update checks only for active apps.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback),
                       std::set<std::string>(ids.begin(), ids.end())));
  }

  void GetAndClearActiveBits(
      const std::vector<std::string>& ids,
      base::OnceCallback<void(const std::set<std::string>&)> callback)
      override {
    // Every requested app is active, so there is nothing to clear.
    GetActiveBits(ids, std::move(callback));
  }

  int GetDaysSinceLastActive(const std::string& id) const override {
    // Always use DateLast counting, never DaysSince.
    return kUnknown;
  }

  int GetDaysSinceLastRollCall(const std::string& id) const override {
    // Always use DateLast counting, never DaysSince.
    return kUnknown;
  }
};

}  // namespace

ActivityReporterConfigurator::ActivityReporterConfigurator(
    base::RepeatingCallback<PrefService*()> pref_service_provider,
    scoped_refptr<update_client::NetworkFetcherFactory> network_fetcher_factory,
    base::RepeatingCallback<version_info::Channel()> channel_provider,
    bool per_user_install)
    : pref_service_provider_(pref_service_provider),
      persisted_data_(update_client::CreatePersistedData(
          std::move(pref_service_provider),
          std::make_unique<ActivityService>())),
      network_fetcher_factory_(std::move(network_fetcher_factory)),
      channel_provider_(std::move(channel_provider)),
      per_user_install_(per_user_install) {}

ActivityReporterConfigurator::~ActivityReporterConfigurator() = default;

base::TimeDelta ActivityReporterConfigurator::InitialDelay() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return base::Seconds(0);
}

base::TimeDelta ActivityReporterConfigurator::NextCheckDelay() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return base::Seconds(0);
}

base::TimeDelta ActivityReporterConfigurator::OnDemandDelay() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return base::Seconds(0);
}

base::TimeDelta ActivityReporterConfigurator::UpdateDelay() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return base::Seconds(0);
}

std::vector<GURL> ActivityReporterConfigurator::UpdateUrl() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return {GURL(kUrl)};
}

std::vector<GURL> ActivityReporterConfigurator::PingUrl() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return {GURL(kUrl)};
}

std::string ActivityReporterConfigurator::GetProdId() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return "activity_reporter";
}

base::Version ActivityReporterConfigurator::GetBrowserVersion() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return version_info::GetVersion();
}

std::string ActivityReporterConfigurator::GetChannel() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return std::string{version_info::GetChannelString(channel_provider_.Run())};
}

std::string ActivityReporterConfigurator::GetLang() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return {};
}

std::string ActivityReporterConfigurator::GetOSLongName() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return std::string{version_info::GetOSType()};
}

std::string ActivityReporterConfigurator::GetDeviceFormFactor() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return std::string(ui::DeviceFormFactorToString(ui::GetDeviceFormFactor()));
}

base::flat_map<std::string, std::string>
ActivityReporterConfigurator::ExtraRequestParams() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return {};
}

std::string ActivityReporterConfigurator::GetDownloadPreference() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return {};
}

scoped_refptr<update_client::NetworkFetcherFactory>
ActivityReporterConfigurator::GetNetworkFetcherFactory() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return network_fetcher_factory_;
}

scoped_refptr<update_client::CrxDownloaderFactory>
ActivityReporterConfigurator::GetCrxDownloaderFactory() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Every component that the reporter passes to update_client has updates
  // disabled, so even if the server returns an update, update_client doesn't
  // try to apply it.
  NOTREACHED();
}

scoped_refptr<update_client::UnzipperFactory>
ActivityReporterConfigurator::GetUnzipperFactory() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // update_client calls this to build the pipeline of an offered update,
  // before it ends that update with an update-disabled error. The reporter
  // relies on the server never offering an update for its app ids.
  NOTREACHED();
}

scoped_refptr<update_client::PatcherFactory>
ActivityReporterConfigurator::GetPatcherFactory() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // update_client calls this to build the pipeline of an offered update,
  // before it ends that update with an update-disabled error. The reporter
  // relies on the server never offering an update for its app ids.
  NOTREACHED();
}

bool ActivityReporterConfigurator::EnabledBackgroundDownloader() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return false;
}

bool ActivityReporterConfigurator::EnabledCupSigning() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return true;
}

PrefService* ActivityReporterConfigurator::GetPrefService() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return pref_service_provider_.Run();
}

update_client::PersistedData* ActivityReporterConfigurator::GetPersistedData()
    const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return persisted_data_.get();
}

bool ActivityReporterConfigurator::IsPerUserInstall() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return per_user_install_;
}

std::unique_ptr<update_client::ProtocolHandlerFactory>
ActivityReporterConfigurator::GetProtocolHandlerFactory() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return std::make_unique<update_client::ProtocolHandlerFactoryJSON>();
}

std::optional<bool> ActivityReporterConfigurator::IsMachineExternallyManaged()
    const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  policy::PlatformManagementService* service =
      policy::PlatformManagementService::GetInstance();
  // Use GetManagementAuthorityTrustworthinessForPolicyLoading() instead of
  // GetManagementAuthorityTrustworthiness(): on Windows, the latter counts
  // per-user Azure AD workplace joins (personal devices with a linked
  // work/school account), whereas this reports machine-level management
  // (device-level join). >= TRUSTED also excludes LOW-trust local policies.
  return service &&
         service->GetManagementAuthorityTrustworthinessForPolicyLoading() >=
             policy::ManagementAuthorityTrustworthiness::TRUSTED;
}

update_client::UpdaterStateProvider
ActivityReporterConfigurator::GetUpdaterStateProvider() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return base::BindRepeating([](bool /*is_machine*/) {
    return update_client::UpdaterStateAttributes();
  });
}

scoped_refptr<update_client::CrxCache>
ActivityReporterConfigurator::GetCrxCache() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return base::MakeRefCounted<update_client::CrxCache>(std::nullopt);
}

std::optional<base::FilePath>
ActivityReporterConfigurator::GetDownloadCacheRoot() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return std::nullopt;
}

#if BUILDFLAG(CHROME_FOR_TESTING)
std::vector<std::string> ActivityReporterConfigurator::GetRequiredComponents()
    const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // `activity_reporter` does not install components, so it requires none.
  return {};
}
#endif

bool ActivityReporterConfigurator::IsConnectionMetered() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // activity_reporter won't apply updates, so it does not matter what this
  // returns.
  return false;
}

bool ActivityReporterConfigurator::IsVisiblePageLoading() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return false;
}

}  // namespace activity_reporter
