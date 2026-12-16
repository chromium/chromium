// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/cloud_content_scanning/test/cloud_content_scanning_test_utils.h"

#import <optional>

#import "base/check.h"
#import "base/json/json_reader.h"
#import "base/values.h"
#import "components/enterprise/connectors/core/common.h"
#import "components/policy/core/common/policy_types.h"
#import "components/prefs/pref_service.h"

namespace enterprise_connectors {

void SetBulkDataEntryRuleForTesting(PrefService* prefs,
                                    bool block_until_verdict) {
  CHECK(prefs);
  std::optional<base::Value> rule = base::JSONReader::Read(
      R"([
          {
            "service_provider": "google",
            "enable": [
              {"url_list": ["*"], "tags": ["dlp"]}
            ]
          }
        ])",
      base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  CHECK(rule.has_value());
  if (!block_until_verdict) {
    rule->GetList()[0].GetDict().Set("block_until_verdict", 0);
  }
  prefs->Set(AnalysisConnectorPref(AnalysisConnector::BULK_DATA_ENTRY), *rule);
  prefs->SetInteger(
      AnalysisConnectorScopePref(AnalysisConnector::BULK_DATA_ENTRY),
      policy::POLICY_SCOPE_MACHINE);
}

}  // namespace enterprise_connectors
