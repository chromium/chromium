// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SERVICES_APP_SERVICE_PUBLIC_CPP_INTENT_FILTER_UTIL_H_
#define COMPONENTS_SERVICES_APP_SERVICE_PUBLIC_CPP_INTENT_FILTER_UTIL_H_

// Utility functions for creating an App Service intent filter.

#include <string>

#include "base/values.h"
#include "components/services/app_service/public/cpp/intent_filter.h"
#include "url/gurl.h"

namespace apps_util {

extern const char kValueKey[];
extern const char kMatchTypeKey[];
extern const char kConditionTypeKey[];
extern const char kConditionValuesKey[];
extern const char kConditionsKey[];
extern const char kActivityNameKey[];
extern const char kActivityLabelKey[];

// Create intent filter for URL scope, with prefix matching only for the path.
// e.g. filter created for https://www.google.com/ will match any URL that
// started with https://www.google.com/*.

// TODO(crbug.com/40134747): Update/add all related unit tests to test with
// action view.
apps::IntentFilterPtr MakeIntentFilterForUrlScope(
    const GURL& url,
    bool omit_port_for_testing = false);

// Check if the two intent filters have overlap. i.e. they can handle same
// intent with same match level.
bool FiltersHaveOverlap(const apps::IntentFilterPtr& filter1,
                        const apps::IntentFilterPtr& filter2);

// Upgrade the filter to contain action view.
void UpgradeFilter(apps::IntentFilterPtr& filter);

// Returns true if `condition_value` represents a valid `host[:port]` authority
// for an HTTP/HTTPS supported link: a non-empty canonical lowercase ASCII host
// (compliant domain name, canonical dotted-quad IPv4, or canonical bracketed
// IPv6), an optional canonical decimal port in `0..65535` (no leading zeros),
// and either `kLiteral` (no leading or trailing `.`) or `kSuffix` (a non-IP
// domain with a leading `.` that is not an ICANN public suffix and has no
// trailing `.`).
bool IsValidSupportedLinkAuthority(const apps::ConditionValue& condition_value);

// Checks if the `intent_filter` is a supported link for `app_id`, i.e. it has
// the "view" action, an http or https scheme, at least one authority condition
// where every value is a valid non-empty literal or suffix host, and at least
// one path pattern.
bool IsSupportedLinkForApp(const std::string& app_id,
                           const apps::IntentFilterPtr& intent_filter);

// If |intent_filter| matches a URL by prefix, return the length of the longest
// match. For example, if the filter matches "https://example.org/app/*", the
// longest match for the URL "https://example.org/app/foo/bar" is the length of
// "https://example.org/app/" (24). If |intent_filter| does not match |url|, or
// if the filter does not match a prefix (e.g. glob), 0 is returned.
size_t IntentFilterUrlMatchLength(const apps::IntentFilterPtr& intent_filter,
                                  const GURL& url);

// Returns all of the links that this intent filter would accept, to be used
// in listing all of the supported links for a given app.
std::set<std::string> GetSupportedLinksForAppManagement(
    const apps::IntentFilterPtr& intent_filter);

// Converts `condition_value` to base::DictValue, e.g.:
// {
//    "value": "xx",
//    "match_type": 2,
// }
base::DictValue ConvertConditionValueToDict(
    const apps::ConditionValuePtr& condition_value);

// Converts base::DictValue to ConditionValue.
apps::ConditionValuePtr ConvertDictToConditionValue(
    const base::DictValue& dict);

// Converts `condition` to base::DictValue, e.g.:
// {
//    "condition_type": 3,
//    "condition_values":
//      {{"value": "xx", "match_type": 2},
//       {"value": "yy", "match_type": 3}},
// }
base::DictValue ConvertConditionToDict(const apps::ConditionPtr& condition);

// Converts base::DictValue to Condition.
apps::ConditionPtr ConvertDictToCondition(const base::DictValue& dict);

// Converts `IntentFilter` to base::ListValue, e.g.:
// {
//   {
//    "condition_type": 3,
//    "condition_values":
//      {{"value": "xx", "match_type": 2},
//       {"value": "yy", "match_type": 3}},
//   },
//   {
//    "condition_type": 2,
//    "condition_values":
//      {{"value": "aa", "match_type": 2},
//       {"value": "bb", "match_type": 3}},
//   },
// }
base::ListValue ConvertIntentFilterConditionsToList(
    const apps::IntentFilterPtr& intent_filter);

// Converts base::ListValue to IntentFilter.
apps::IntentFilterPtr ConvertListToIntentFilterConditions(
    const base::ListValue* value);

// Converts `IntentFilter` to base::DictValue, e.g.:
// {
//   "conditions":
//     {
//       {
//         "condition_type": 3,
//         "condition_values":
//           {{"value": "xx", "match_type": 2},
//            {"value": "yy", "match_type": 3}},
//       },
//       {
//         "condition_type": 2,
//         "condition_values":
//           {{"value": "aa", "match_type": 2},
//            {"value": "bb", "match_type": 3}},
//       }},
//   "activity_name": "name",
//   "activity_label": "label",
// }
base::DictValue ConvertIntentFilterToDict(
    const apps::IntentFilterPtr& intent_filter);

// Converts base::DictValue to IntentFilter.
apps::IntentFilterPtr ConvertDictToIntentFilter(const base::DictValue* dict);

}  // namespace apps_util

#endif  // COMPONENTS_SERVICES_APP_SERVICE_PUBLIC_CPP_INTENT_FILTER_UTIL_H_
