// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_ENTERPRISE_CLOUD_CONTENT_SCANNING_TEST_CLOUD_CONTENT_SCANNING_TEST_UTILS_H_
#define IOS_CHROME_BROWSER_ENTERPRISE_CLOUD_CONTENT_SCANNING_TEST_CLOUD_CONTENT_SCANNING_TEST_UTILS_H_

class PrefService;

namespace enterprise_connectors {

// Configures a machine-scoped Bulk Data Entry cloud content scanning rule on
// `prefs`. When `block_until_verdict` is false, configures an audit-only
// (non-blocking) rule.
void SetBulkDataEntryRuleForTesting(PrefService* prefs,
                                    bool block_until_verdict = true);

}  // namespace enterprise_connectors

#endif  // IOS_CHROME_BROWSER_ENTERPRISE_CLOUD_CONTENT_SCANNING_TEST_CLOUD_CONTENT_SCANNING_TEST_UTILS_H_
