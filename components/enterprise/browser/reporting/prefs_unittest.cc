// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/browser/reporting/prefs.h"

#include "base/memory/scoped_refptr.h"
#include "components/enterprise/browser/reporting/common_pref_names.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_reporting {

namespace {

bool IsClearedOnSignout(const user_prefs::PrefRegistrySyncable& registry,
                        const char* pref_name) {
  return registry.GetRegistrationFlags(pref_name) &
         user_prefs::PrefRegistrySyncable::CLEAR_ON_SIGNOUT;
}

}  // namespace

TEST(EnterpriseReportingPrefsTest, ClearOnSignoutFlags) {
  auto registry = base::MakeRefCounted<user_prefs::PrefRegistrySyncable>();
  RegisterProfilePrefs(registry.get());

  const struct {
    const char* pref_name;
    bool clear_on_signout_expected;
  } kTestCases[] = {
      {kLastSignalsUploadAttemptTimestamp, true},
      {kLastSignalsUploadSucceededTimestamp, true},
      {kLastSignalsUploadSucceededConfig, true},
      {kLastUploadTimestamp, false},
      {kLastUploadSucceededTimestamp, false},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.pref_name);
    EXPECT_EQ(test_case.clear_on_signout_expected,
              IsClearedOnSignout(*registry, test_case.pref_name));
  }
}

}  // namespace enterprise_reporting
