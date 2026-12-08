// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/memory/enterprise_memory_limit_pref_observer.h"

#include <algorithm>

#include "base/check_is_test.h"
#include "base/functional/bind.h"
#include "build/build_config.h"
#include "chrome/browser/resource_coordinator/utils.h"
#include "chrome/common/pref_names.h"
#include "components/memory_pressure/multi_source_memory_pressure_monitor.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_source.h"
#endif

namespace memory {

namespace {
const int kMinimalMemoryLimitMb = 1024;
}  // namespace

EnterpriseMemoryLimitPrefObserver::EnterpriseMemoryLimitPrefObserver(
    PrefService* pref_service)
    : pref_service_(pref_service) {
  CHECK(pref_service_, base::NotFatalUntil::M161);
  CHECK(memory_pressure::MultiSourceMemoryPressureMonitor::Get(),
        base::NotFatalUntil::M161);
  evaluator_ = std::make_unique<EnterpriseMemoryLimitEvaluator>(
      memory_pressure::MultiSourceMemoryPressureMonitor::Get()->CreateVoter());

  pref_change_registrar_.Init(pref_service_);
  pref_change_registrar_.Add(
      prefs::kTotalMemoryLimitMb,
      base::BindRepeating(&EnterpriseMemoryLimitPrefObserver::GetPref,
                          base::Unretained(this)));
  GetPref();
}

EnterpriseMemoryLimitPrefObserver::~EnterpriseMemoryLimitPrefObserver() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (evaluator_->IsRunning()) {
#if !BUILDFLAG(IS_ANDROID)
    resource_coordinator::GetTabLifecycleUnitSource()
        ->SetMemoryLimitEnterprisePolicyFlag(false);
#endif
    evaluator_->Stop();
  }
}

bool EnterpriseMemoryLimitPrefObserver::PlatformIsSupported() {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  return true;
#else
  return false;
#endif
}

// static
void EnterpriseMemoryLimitPrefObserver::RegisterPrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterIntegerPref(prefs::kTotalMemoryLimitMb,
                                kMinimalMemoryLimitMb);
}

bool EnterpriseMemoryLimitPrefObserver::IsRunningForTesting() const {
  CHECK_IS_TEST();
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return evaluator_->IsRunning();
}

uint64_t EnterpriseMemoryLimitPrefObserver::GetLimitMbForTesting() const {
  CHECK_IS_TEST();
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return evaluator_->memory_limit_mb_for_testing();  // IN-TEST
}

void EnterpriseMemoryLimitPrefObserver::GetPref() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const PrefService::Preference* pref =
      pref_service_->FindPreference(prefs::kTotalMemoryLimitMb);

  if (pref->IsManaged()) {
    if (!evaluator_->IsRunning()) {
      evaluator_->Start();
    }
    evaluator_->SetMemoryLimitMb(
        std::max(pref->GetValue()->GetInt(), kMinimalMemoryLimitMb));
  } else if (evaluator_->IsRunning()) {
    evaluator_->Stop();
  }

#if !BUILDFLAG(IS_ANDROID)
  resource_coordinator::GetTabLifecycleUnitSource()
      ->SetMemoryLimitEnterprisePolicyFlag(pref->IsManaged());
#endif
}

}  // namespace memory
