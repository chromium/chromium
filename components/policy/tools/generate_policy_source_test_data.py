# Copyright 2021 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

# pylint: disable=line-too-long
# Disable this warning because shortening the lines in this file to 80
# characters will negatively impact readability as the strings will no longer
# look the same as the output files.

EXPECTED_CLOUD_POLICY_PROTOBUF = '''
syntax = "proto2";

option optimize_for = LITE_RUNTIME;

package enterprise_management;

option go_package="chromium/policy/enterprise_management_proto";

import "policy_common_definitions.proto";

message CloudPolicySubProto1 {
  optional BooleanPolicyProto ChunkOneFirstFieldBooleanPolicy = 1;
  optional BooleanPolicyProto ChunkOneLastFieldBooleanPolicy = 800;
}

message CloudPolicySubProto2 {
  optional StringPolicyProto ChunkTwoFirstFieldStringPolicy = 1;
  optional StringPolicyProto ChunkTwoLastFieldStringPolicy = 800;
}

message CloudPolicySubProto3 {
  optional BooleanPolicyProto SensitivePolicyForMultiplePlatforms = 3;
  optional BooleanPolicyProto SensitivePolicyForChromeOSOnly = 4;
  optional BooleanPolicyProto SensitivePolicyForChromeOSFuture = 6;
  optional BooleanPolicyProto SensitivePolicyForChromeOSDeprecated = 7;
  optional IntegerPolicyProto ExampleIntPolicy = 8;
  optional StringListPolicyProto ExampleListPolicy = 9;
  optional StringPolicyProto ExampleDictPolicy = 10;
  optional StringPolicyProto ExampleExternalPolicy = 11;
}

message CloudPolicySettings {
  optional StringPolicyProto ExampleStringPolicy = 3;
  optional BooleanPolicyProto ExampleBoolPolicy = 4;
  optional BooleanPolicyProto ExampleBoolMergeMetapolicy = 5;
  optional BooleanPolicyProto ExampleBoolPrecedenceMetapolicy = 6;
  optional BooleanPolicyProto CloudOnlyPolicy = 7;
  optional StringPolicyProto CloudManagementEnrollmentToken = 8;
  optional BooleanPolicyProto ExampleConflictingPolicy = 12;
  optional BooleanPolicyProto ChunkZeroLastFieldBooleanPolicy = 1042;
  optional CloudPolicySubProto1 subProto1 = 1043;
  optional CloudPolicySubProto2 subProto2 = 1044;
  optional CloudPolicySubProto3 subProto3 = 1045;
}
'''

EXPECTED_CLOUD_POLICY_PROTOBUF_NO_CHUNKING = '''
syntax = "proto2";

option optimize_for = LITE_RUNTIME;

package enterprise_management;

option go_package="chromium/policy/enterprise_management_proto";

import "policy_common_definitions.proto";

message CloudPolicySettings {
  optional StringPolicyProto ExampleStringPolicy = 3;
  optional BooleanPolicyProto ExampleBoolPolicy = 4;
  optional BooleanPolicyProto ExampleBoolMergeMetapolicy = 5;
  optional BooleanPolicyProto ExampleBoolPrecedenceMetapolicy = 6;
  optional BooleanPolicyProto CloudOnlyPolicy = 7;
  optional StringPolicyProto CloudManagementEnrollmentToken = 8;
  optional BooleanPolicyProto ExampleConflictingPolicy = 12;
  optional BooleanPolicyProto ChunkZeroLastFieldBooleanPolicy = 1042;
  optional BooleanPolicyProto ChunkOneFirstFieldBooleanPolicy = 1043;
  optional BooleanPolicyProto ChunkOneLastFieldBooleanPolicy = 1842;
  optional StringPolicyProto ChunkTwoFirstFieldStringPolicy = 1843;
  optional StringPolicyProto ChunkTwoLastFieldStringPolicy = 2642;
  optional BooleanPolicyProto SensitivePolicyForMultiplePlatforms = 2645;
  optional BooleanPolicyProto SensitivePolicyForChromeOSOnly = 2646;
  optional BooleanPolicyProto SensitivePolicyForChromeOSFuture = 2648;
  optional BooleanPolicyProto SensitivePolicyForChromeOSDeprecated = 2649;
  optional IntegerPolicyProto ExampleIntPolicy = 2650;
  optional StringListPolicyProto ExampleListPolicy = 2651;
  optional StringPolicyProto ExampleDictPolicy = 2652;
  optional StringPolicyProto ExampleExternalPolicy = 2653;
}
'''

EXPECTED_CHROME_SETTINGS_PROTOBUF = """
syntax = "proto2";

option optimize_for = LITE_RUNTIME;

package enterprise_management;

option go_package="chromium/policy/enterprise_management_proto";

// For StringList and PolicyOptions.
import "policy_common_definitions.proto";

// PBs for individual settings.

// ExampleStringPolicy caption
//
// ExampleStringPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message ExampleStringPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional string ExampleStringPolicy = 2;
}

// ExampleBoolPolicy caption
//
// ExampleBoolPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message ExampleBoolPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool ExampleBoolPolicy = 2;
}

// ExampleBoolMergeMetapolicy caption
//
// ExampleBoolMergeMetapolicy desc
//
// Supported on: android, chrome_os, fuchsia, ios, linux, mac, win
message ExampleBoolMergeMetapolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool ExampleBoolMergeMetapolicy = 2;
}

// ExampleBoolPrecedenceMetapolicy caption
//
// ExampleBoolPrecedenceMetapolicy desc
//
// Supported on: android, chrome_os, ios, linux, mac, win
message ExampleBoolPrecedenceMetapolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool ExampleBoolPrecedenceMetapolicy = 2;
}

// CloudOnlyPolicy caption
//
// CloudOnlyPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message CloudOnlyPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool CloudOnlyPolicy = 2;
}

// CloudManagementEnrollmentToken caption
//
// CloudManagementEnrollmentToken desc
//
// Supported on: android, chrome_os, linux, mac, win
message CloudManagementEnrollmentTokenProto {
  optional PolicyOptions policy_options = 1;
  optional string CloudManagementEnrollmentToken = 2;
}

// DeprecatedNotGenerated caption
//
// DeprecatedNotGenerated desc
//
// Supported on:
message DeprecatedNotGeneratedProto {
  optional PolicyOptions policy_options = 1;
  optional string DeprecatedNotGenerated = 2;
}

// UnsupportedPolicy caption
//
// UnsupportedPolicy desc
//
// Supported on:
message UnsupportedPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional string UnsupportedPolicy = 2;
}

// ExampleConflictingPolicy caption
//
// ExampleConflictingPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message ExampleConflictingPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool ExampleConflictingPolicy = 2;
}

// ChunkZeroLastFieldBooleanPolicy caption
//
// ChunkZeroLastFieldBooleanPolicy desc.
//
// Supported on: android, chrome_os, linux, mac, win
message ChunkZeroLastFieldBooleanPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool ChunkZeroLastFieldBooleanPolicy = 2;
}

// ChunkOneFirstFieldBooleanPolicy caption
//
// ChunkOneFirstFieldBooleanPolicy desc.
//
// Supported on: android, chrome_os, linux, mac, win
message ChunkOneFirstFieldBooleanPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool ChunkOneFirstFieldBooleanPolicy = 2;
}

// ChunkOneLastFieldBooleanPolicy caption
//
// ChunkOneLastFieldBooleanPolicy desc.
//
// Supported on: android, chrome_os, linux, mac, win
message ChunkOneLastFieldBooleanPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool ChunkOneLastFieldBooleanPolicy = 2;
}

// ChunkTwoFirstFieldStringPolicy caption
//
// ChunkTwoFirstFieldStringPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message ChunkTwoFirstFieldStringPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional string ChunkTwoFirstFieldStringPolicy = 2;
}

// ChunkTwoLastFieldStringPolicy caption
//
// ChunkTwoLastFieldStringPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message ChunkTwoLastFieldStringPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional string ChunkTwoLastFieldStringPolicy = 2;
}

// SensitivePolicyForMultiplePlatforms caption
//
// SensitivePolicyForMultiplePlatforms desc
//
// Supported on: android, chrome_os, linux, mac, win
message SensitivePolicyForMultiplePlatformsProto {
  optional PolicyOptions policy_options = 1;
  optional bool SensitivePolicyForMultiplePlatforms = 2;
}

// SensitivePolicyForChromeOSOnly caption
//
// SensitivePolicyForChromeOSOnly desc
//
// Supported on: chrome_os
message SensitivePolicyForChromeOSOnlyProto {
  optional PolicyOptions policy_options = 1;
  optional bool SensitivePolicyForChromeOSOnly = 2;
}

// SensitivePolicyForUnsupportedPlatform caption
//
// It should neither be generated nor listed as sensitive.
//
// Supported on: win
message SensitivePolicyForUnsupportedPlatformProto {
  optional PolicyOptions policy_options = 1;
  optional bool SensitivePolicyForUnsupportedPlatform = 2;
}

// SensitivePolicyForChromeOSFuture caption
//
// SensitivePolicyForChromeOSFuture desc
//
// Supported on: chrome_os
message SensitivePolicyForChromeOSFutureProto {
  optional PolicyOptions policy_options = 1;
  optional bool SensitivePolicyForChromeOSFuture = 2;
}

// SensitivePolicyForChromeOSDeprecated caption
//
// SensitivePolicyForChromeOSDeprecated desc
//
// Supported on: chrome_os
message SensitivePolicyForChromeOSDeprecatedProto {
  optional PolicyOptions policy_options = 1;
  optional bool SensitivePolicyForChromeOSDeprecated = 2;
}

// ExampleIntPolicy caption
//
// ExampleIntPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message ExampleIntPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional int64 ExampleIntPolicy = 2;
}

// ExampleListPolicy caption
//
// ExampleListPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message ExampleListPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional StringList ExampleListPolicy = 2;
}

// ExampleDictPolicy caption
//
// ExampleDictPolicy desc
//
// Value schema:
// {
//     "type": "object"
// }
//
// Supported on: android, chrome_os, linux, mac, win
message ExampleDictPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional string ExampleDictPolicy = 2;
}

// ExampleExternalPolicy caption
//
// ExampleExternalPolicy desc
//
// Supported on: chrome_os, linux, mac, win
message ExampleExternalPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional string ExampleExternalPolicy = 2;
}

// --------------------------------------------------
// PBs for policies with ID > 1040.

message ChromeSettingsSubProto1 {
  optional ChunkOneFirstFieldBooleanPolicyProto ChunkOneFirstFieldBooleanPolicy = 1;
  optional ChunkOneLastFieldBooleanPolicyProto ChunkOneLastFieldBooleanPolicy = 800;
}

message ChromeSettingsSubProto2 {
  optional ChunkTwoFirstFieldStringPolicyProto ChunkTwoFirstFieldStringPolicy = 1;
  optional ChunkTwoLastFieldStringPolicyProto ChunkTwoLastFieldStringPolicy = 800;
}

message ChromeSettingsSubProto3 {
  optional SensitivePolicyForMultiplePlatformsProto SensitivePolicyForMultiplePlatforms = 3;
  optional SensitivePolicyForChromeOSOnlyProto SensitivePolicyForChromeOSOnly = 4;
  optional SensitivePolicyForUnsupportedPlatformProto SensitivePolicyForUnsupportedPlatform = 5;
  optional SensitivePolicyForChromeOSFutureProto SensitivePolicyForChromeOSFuture = 6;
  optional SensitivePolicyForChromeOSDeprecatedProto SensitivePolicyForChromeOSDeprecated = 7;
  optional ExampleIntPolicyProto ExampleIntPolicy = 8;
  optional ExampleListPolicyProto ExampleListPolicy = 9;
  optional ExampleDictPolicyProto ExampleDictPolicy = 10;
  optional ExampleExternalPolicyProto ExampleExternalPolicy = 11;
}

// --------------------------------------------------
// Big wrapper PB containing the above groups.

message ChromeSettingsProto {
  optional ExampleStringPolicyProto ExampleStringPolicy = 3;
  optional ExampleBoolPolicyProto ExampleBoolPolicy = 4;
  optional ExampleBoolMergeMetapolicyProto ExampleBoolMergeMetapolicy = 5;
  optional ExampleBoolPrecedenceMetapolicyProto ExampleBoolPrecedenceMetapolicy = 6;
  optional CloudOnlyPolicyProto CloudOnlyPolicy = 7;
  optional CloudManagementEnrollmentTokenProto CloudManagementEnrollmentToken = 8;
  optional DeprecatedNotGeneratedProto DeprecatedNotGenerated = 10;
  optional UnsupportedPolicyProto UnsupportedPolicy = 11;
  optional ExampleConflictingPolicyProto ExampleConflictingPolicy = 12;
  optional ChunkZeroLastFieldBooleanPolicyProto ChunkZeroLastFieldBooleanPolicy = 1042;
  optional ChromeSettingsSubProto1 subProto1 = 1043;
  optional ChromeSettingsSubProto2 subProto2 = 1044;
  optional ChromeSettingsSubProto3 subProto3 = 1045;
}
"""

EXPECTED_CHROME_SETTINGS_PROTOBUF_NO_CHUNKING = """
syntax = "proto2";

option optimize_for = LITE_RUNTIME;

package enterprise_management;

option go_package="chromium/policy/enterprise_management_proto";

// For StringList and PolicyOptions.
import "policy_common_definitions.proto";

// PBs for individual settings.

// ExampleStringPolicy caption
//
// ExampleStringPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message ExampleStringPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional string ExampleStringPolicy = 2;
}

// ExampleBoolPolicy caption
//
// ExampleBoolPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message ExampleBoolPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool ExampleBoolPolicy = 2;
}

// ExampleBoolMergeMetapolicy caption
//
// ExampleBoolMergeMetapolicy desc
//
// Supported on: android, chrome_os, fuchsia, ios, linux, mac, win
message ExampleBoolMergeMetapolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool ExampleBoolMergeMetapolicy = 2;
}

// ExampleBoolPrecedenceMetapolicy caption
//
// ExampleBoolPrecedenceMetapolicy desc
//
// Supported on: android, chrome_os, ios, linux, mac, win
message ExampleBoolPrecedenceMetapolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool ExampleBoolPrecedenceMetapolicy = 2;
}

// CloudOnlyPolicy caption
//
// CloudOnlyPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message CloudOnlyPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool CloudOnlyPolicy = 2;
}

// CloudManagementEnrollmentToken caption
//
// CloudManagementEnrollmentToken desc
//
// Supported on: android, chrome_os, linux, mac, win
message CloudManagementEnrollmentTokenProto {
  optional PolicyOptions policy_options = 1;
  optional string CloudManagementEnrollmentToken = 2;
}

// DeprecatedNotGenerated caption
//
// DeprecatedNotGenerated desc
//
// Supported on:
message DeprecatedNotGeneratedProto {
  optional PolicyOptions policy_options = 1;
  optional string DeprecatedNotGenerated = 2;
}

// UnsupportedPolicy caption
//
// UnsupportedPolicy desc
//
// Supported on:
message UnsupportedPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional string UnsupportedPolicy = 2;
}

// ExampleConflictingPolicy caption
//
// ExampleConflictingPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message ExampleConflictingPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool ExampleConflictingPolicy = 2;
}

// ChunkZeroLastFieldBooleanPolicy caption
//
// ChunkZeroLastFieldBooleanPolicy desc.
//
// Supported on: android, chrome_os, linux, mac, win
message ChunkZeroLastFieldBooleanPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool ChunkZeroLastFieldBooleanPolicy = 2;
}

// ChunkOneFirstFieldBooleanPolicy caption
//
// ChunkOneFirstFieldBooleanPolicy desc.
//
// Supported on: android, chrome_os, linux, mac, win
message ChunkOneFirstFieldBooleanPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool ChunkOneFirstFieldBooleanPolicy = 2;
}

// ChunkOneLastFieldBooleanPolicy caption
//
// ChunkOneLastFieldBooleanPolicy desc.
//
// Supported on: android, chrome_os, linux, mac, win
message ChunkOneLastFieldBooleanPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional bool ChunkOneLastFieldBooleanPolicy = 2;
}

// ChunkTwoFirstFieldStringPolicy caption
//
// ChunkTwoFirstFieldStringPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message ChunkTwoFirstFieldStringPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional string ChunkTwoFirstFieldStringPolicy = 2;
}

// ChunkTwoLastFieldStringPolicy caption
//
// ChunkTwoLastFieldStringPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message ChunkTwoLastFieldStringPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional string ChunkTwoLastFieldStringPolicy = 2;
}

// SensitivePolicyForMultiplePlatforms caption
//
// SensitivePolicyForMultiplePlatforms desc
//
// Supported on: android, chrome_os, linux, mac, win
message SensitivePolicyForMultiplePlatformsProto {
  optional PolicyOptions policy_options = 1;
  optional bool SensitivePolicyForMultiplePlatforms = 2;
}

// SensitivePolicyForChromeOSOnly caption
//
// SensitivePolicyForChromeOSOnly desc
//
// Supported on: chrome_os
message SensitivePolicyForChromeOSOnlyProto {
  optional PolicyOptions policy_options = 1;
  optional bool SensitivePolicyForChromeOSOnly = 2;
}

// SensitivePolicyForUnsupportedPlatform caption
//
// It should neither be generated nor listed as sensitive.
//
// Supported on: win
message SensitivePolicyForUnsupportedPlatformProto {
  optional PolicyOptions policy_options = 1;
  optional bool SensitivePolicyForUnsupportedPlatform = 2;
}

// SensitivePolicyForChromeOSFuture caption
//
// SensitivePolicyForChromeOSFuture desc
//
// Supported on: chrome_os
message SensitivePolicyForChromeOSFutureProto {
  optional PolicyOptions policy_options = 1;
  optional bool SensitivePolicyForChromeOSFuture = 2;
}

// SensitivePolicyForChromeOSDeprecated caption
//
// SensitivePolicyForChromeOSDeprecated desc
//
// Supported on: chrome_os
message SensitivePolicyForChromeOSDeprecatedProto {
  optional PolicyOptions policy_options = 1;
  optional bool SensitivePolicyForChromeOSDeprecated = 2;
}

// ExampleIntPolicy caption
//
// ExampleIntPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message ExampleIntPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional int64 ExampleIntPolicy = 2;
}

// ExampleListPolicy caption
//
// ExampleListPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message ExampleListPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional StringList ExampleListPolicy = 2;
}

// ExampleDictPolicy caption
//
// ExampleDictPolicy desc
//
// Value schema:
// {
//     "type": "object"
// }
//
// Supported on: android, chrome_os, linux, mac, win
message ExampleDictPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional string ExampleDictPolicy = 2;
}

// ExampleExternalPolicy caption
//
// ExampleExternalPolicy desc
//
// Supported on: chrome_os, linux, mac, win
message ExampleExternalPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional string ExampleExternalPolicy = 2;
}

// --------------------------------------------------
// Big wrapper PB containing the above groups.

message ChromeSettingsProto {
  optional ExampleStringPolicyProto ExampleStringPolicy = 3;
  optional ExampleBoolPolicyProto ExampleBoolPolicy = 4;
  optional ExampleBoolMergeMetapolicyProto ExampleBoolMergeMetapolicy = 5;
  optional ExampleBoolPrecedenceMetapolicyProto ExampleBoolPrecedenceMetapolicy = 6;
  optional CloudOnlyPolicyProto CloudOnlyPolicy = 7;
  optional CloudManagementEnrollmentTokenProto CloudManagementEnrollmentToken = 8;
  optional DeprecatedNotGeneratedProto DeprecatedNotGenerated = 10;
  optional UnsupportedPolicyProto UnsupportedPolicy = 11;
  optional ExampleConflictingPolicyProto ExampleConflictingPolicy = 12;
  optional ChunkZeroLastFieldBooleanPolicyProto ChunkZeroLastFieldBooleanPolicy = 1042;
  optional ChunkOneFirstFieldBooleanPolicyProto ChunkOneFirstFieldBooleanPolicy = 1043;
  optional ChunkOneLastFieldBooleanPolicyProto ChunkOneLastFieldBooleanPolicy = 1842;
  optional ChunkTwoFirstFieldStringPolicyProto ChunkTwoFirstFieldStringPolicy = 1843;
  optional ChunkTwoLastFieldStringPolicyProto ChunkTwoLastFieldStringPolicy = 2642;
  optional SensitivePolicyForMultiplePlatformsProto SensitivePolicyForMultiplePlatforms = 2645;
  optional SensitivePolicyForChromeOSOnlyProto SensitivePolicyForChromeOSOnly = 2646;
  optional SensitivePolicyForUnsupportedPlatformProto SensitivePolicyForUnsupportedPlatform = 2647;
  optional SensitivePolicyForChromeOSFutureProto SensitivePolicyForChromeOSFuture = 2648;
  optional SensitivePolicyForChromeOSDeprecatedProto SensitivePolicyForChromeOSDeprecated = 2649;
  optional ExampleIntPolicyProto ExampleIntPolicy = 2650;
  optional ExampleListPolicyProto ExampleListPolicy = 2651;
  optional ExampleDictPolicyProto ExampleDictPolicy = 2652;
  optional ExampleExternalPolicyProto ExampleExternalPolicy = 2653;
}
"""

EXPECTED_POLICY_PROTO = '''\
// ExampleStringPolicy caption
//
// ExampleStringPolicy desc
//
// Supported on: android, chrome_os, linux, mac, win
message ExampleStringPolicyProto {
  optional PolicyOptions policy_options = 1;
  optional string ExampleStringPolicy = 2;
}
'''

EXPECTED_POLICY_CONSTANTS_HEADER = '''
#ifndef COMPONENTS_POLICY_POLICY_CONSTANTS_H_
#define COMPONENTS_POLICY_POLICY_CONSTANTS_H_

#include <cstdint>
#include <string>

#include "base/containers/span.h"
#include "components/policy/core/common/policy_details.h"
#include "components/policy/core/common/policy_map.h"

namespace enterprise_management {
class BooleanPolicyProto;
class CloudPolicySettings;
class IntegerPolicyProto;
class StringListPolicyProto;
class StringPolicyProto;
}

namespace em = enterprise_management;

namespace policy::internal {
struct SchemaData;
}

namespace policy {
%(windows_only_part)s
#if BUILDFLAG(IS_CHROMEOS)
// Sets default profile policies values for enterprise users.
void SetEnterpriseUsersProfileDefaults(PolicyMap* policy_map);
// Sets default system-wide policies values for enterprise users.
void SetEnterpriseUsersSystemWideDefaults(PolicyMap* policy_map);
// Sets all default values for enterprise users.
void SetEnterpriseUsersDefaults(PolicyMap* policy_map);
#endif

// Returns the PolicyDetails for |policy| if |policy| is a known
// Chrome policy, otherwise returns nullptr.
const PolicyDetails* GetChromePolicyDetails(
const std::string& policy);

// Returns the schema data of the Chrome policy schema.
const policy::internal::SchemaData* GetChromeSchemaData();

// Key names for the policy settings.
namespace key {

extern const char kExampleStringPolicy[];
extern const char kExampleBoolPolicy[];
extern const char kExampleBoolMergeMetapolicy[];
extern const char kExampleBoolPrecedenceMetapolicy[];
extern const char kCloudOnlyPolicy[];
extern const char kCloudManagementEnrollmentToken[];
extern const char kExampleConflictingPolicy[];
extern const char kChunkZeroLastFieldBooleanPolicy[];
extern const char kChunkOneFirstFieldBooleanPolicy[];
extern const char kChunkOneLastFieldBooleanPolicy[];
extern const char kChunkTwoFirstFieldStringPolicy[];
extern const char kChunkTwoLastFieldStringPolicy[];
extern const char kSensitivePolicyForMultiplePlatforms[];
extern const char kSensitivePolicyForChromeOSOnly[];
extern const char kSensitivePolicyForChromeOSFuture[];
extern const char kSensitivePolicyForChromeOSDeprecated[];
extern const char kExampleIntPolicy[];
extern const char kExampleListPolicy[];
extern const char kExampleDictPolicy[];
extern const char kExampleExternalPolicy[];
extern const char kExampleDeviceOnlyPolicy[];

}  // namespace key

// Group names for the policy settings.
namespace group {


}  // namespace group

struct AtomicGroup {
  const short id;
  const char* policy_group;
  const char* const* policies;
};

extern const AtomicGroup kPolicyAtomicGroupMappings[];

extern const size_t kPolicyAtomicGroupMappingsLength;

// Arrays of metapolicies.
namespace metapolicy {

extern const char* const kMerge[1];
extern const char* const kPrecedence[1];

}  // namespace metapolicy

// The policies that are considered only if the user is part of an AD
// domain on Windows, managed on Mac, or enrolled in Chrome Enterprise Core.
base::span<const char* const> GetSensitivePolicies();

enum class StringPolicyType {
  STRING,
  JSON,
  EXTERNAL,
};

// Read access to the protobufs of all supported boolean user policies.
struct BooleanPolicyAccess {
  const char* policy_key;
  bool per_profile;
  bool (*has_proto)(const em::CloudPolicySettings& policy);
  const em::BooleanPolicyProto& (*get_proto)(
      const em::CloudPolicySettings& policy);
};
extern const std::array<BooleanPolicyAccess, 12> kBooleanPolicyAccess;

// Read access to the protobufs of all supported integer user policies.
struct IntegerPolicyAccess {
  const char* policy_key;
  bool per_profile;
  bool (*has_proto)(const em::CloudPolicySettings& policy);
  const em::IntegerPolicyProto& (*get_proto)(
      const em::CloudPolicySettings& policy);
};
extern const std::array<IntegerPolicyAccess, 1> kIntegerPolicyAccess;

// Read access to the protobufs of all supported string user policies.
struct StringPolicyAccess {
  const char* policy_key;
  bool per_profile;
  bool (*has_proto)(const em::CloudPolicySettings& policy);
  const em::StringPolicyProto& (*get_proto)(
      const em::CloudPolicySettings& policy);
  const StringPolicyType type;
};
extern const std::array<StringPolicyAccess, 6> kStringPolicyAccess;

// Read access to the protobufs of all supported stringlist user policies.
struct StringListPolicyAccess {
  const char* policy_key;
  bool per_profile;
  bool (*has_proto)(const em::CloudPolicySettings& policy);
  const em::StringListPolicyProto& (*get_proto)(
      const em::CloudPolicySettings& policy);
};
extern const std::array<StringListPolicyAccess, 1> kStringListPolicyAccess;

// Wire-format descriptors for supported user policies, sorted by
// (subproto_index, field_number).
enum class CloudPolicyFieldType : uint8_t {
  kBoolean = 0,
  kInteger = 1,
  kString = 2,
  kJson = 3,
  kExternal = 4,
  kStringList = 5,
};

struct CloudPolicyFieldDescriptor {
  uint16_t field_number;
  uint16_t property_node_index;
  uint8_t subproto_index;
  uint8_t type_raw : 3;
  uint8_t per_profile_raw : 1;

  constexpr CloudPolicyFieldType type() const {
    return static_cast<CloudPolicyFieldType>(type_raw);
  }
  constexpr bool per_profile() const { return per_profile_raw != 0; }
};
static_assert(sizeof(CloudPolicyFieldDescriptor) == 6);

inline constexpr uint16_t kFirstCloudPolicySubProtoFieldNumber =
    1043;
inline constexpr uint8_t kCloudPolicySubProtoCount = 3;

base::span<const CloudPolicyFieldDescriptor> GetCloudPolicyFieldDescriptors();
const char* GetCloudPolicyFieldName(
    const CloudPolicyFieldDescriptor& descriptor);

constexpr int64_t kDevicePolicyExternalDataResourceCacheSize = 0;

}  // namespace policy

#endif  // COMPONENTS_POLICY_POLICY_CONSTANTS_H_
'''

EXPECTED_POLICY_CONSTANTS_HEADER_MUTABLE = '''
#ifndef COMPONENTS_POLICY_POLICY_CONSTANTS_MUTABLE_H_
#define COMPONENTS_POLICY_POLICY_CONSTANTS_MUTABLE_H_

#include <cstdint>
#include <string>

#include "base/containers/span.h"
#include "components/policy/core/common/policy_details.h"
#include "components/policy/core/common/policy_map.h"

namespace enterprise_management {
class BooleanPolicyProto;
class CloudPolicySettings;
class IntegerPolicyProto;
class StringListPolicyProto;
class StringPolicyProto;
}

namespace em = enterprise_management;

namespace policy::internal {
struct SchemaData;
}

namespace policy::test {
%(windows_only_part)s
#if BUILDFLAG(IS_CHROMEOS)
// Sets default profile policies values for enterprise users.
void SetEnterpriseUsersProfileDefaults(PolicyMap* policy_map);
// Sets default system-wide policies values for enterprise users.
void SetEnterpriseUsersSystemWideDefaults(PolicyMap* policy_map);
// Sets all default values for enterprise users.
void SetEnterpriseUsersDefaults(PolicyMap* policy_map);
#endif

// Returns the PolicyDetails for |policy| if |policy| is a known
// Chrome policy, otherwise returns nullptr.
const PolicyDetails* GetChromePolicyDetails(
const std::string& policy);

// Returns the schema data of the Chrome policy schema.
const policy::internal::SchemaData* GetChromeSchemaData();

// Key names for the policy settings.
namespace key {

extern const char kExampleStringPolicy[];
extern const char kExampleBoolPolicy[];
extern const char kExampleBoolMergeMetapolicy[];
extern const char kExampleBoolPrecedenceMetapolicy[];
extern const char kCloudOnlyPolicy[];
extern const char kCloudManagementEnrollmentToken[];
extern const char kExampleConflictingPolicy[];
extern const char kChunkZeroLastFieldBooleanPolicy[];
extern const char kChunkOneFirstFieldBooleanPolicy[];
extern const char kChunkOneLastFieldBooleanPolicy[];
extern const char kChunkTwoFirstFieldStringPolicy[];
extern const char kChunkTwoLastFieldStringPolicy[];
extern const char kSensitivePolicyForMultiplePlatforms[];
extern const char kSensitivePolicyForChromeOSOnly[];
extern const char kSensitivePolicyForChromeOSFuture[];
extern const char kSensitivePolicyForChromeOSDeprecated[];
extern const char kExampleIntPolicy[];
extern const char kExampleListPolicy[];
extern const char kExampleDictPolicy[];
extern const char kExampleExternalPolicy[];
extern const char kExampleDeviceOnlyPolicy[];

}  // namespace key

// Group names for the policy settings.
namespace group {


}  // namespace group

struct AtomicGroup {
  const short id;
  const char* policy_group;
  const char* const* policies;
};

extern const AtomicGroup kPolicyAtomicGroupMappings[];

extern const size_t kPolicyAtomicGroupMappingsLength;

// Arrays of metapolicies.
namespace metapolicy {

extern const char* const kMerge[1];
extern const char* const kPrecedence[1];

}  // namespace metapolicy

// The policies that are considered only if the user is part of an AD
// domain on Windows, managed on Mac, or enrolled in Chrome Enterprise Core.
base::span<const char* const> GetSensitivePolicies();

enum class StringPolicyType {
  STRING,
  JSON,
  EXTERNAL,
};

// Read/write access to the protobufs of all supported boolean user policies.
struct BooleanPolicyAccess {
  const char* policy_key;
  bool per_profile;
  bool (*has_proto)(const em::CloudPolicySettings& policy);
  const em::BooleanPolicyProto& (*get_proto)(
      const em::CloudPolicySettings& policy);
  em::BooleanPolicyProto* (*get_proto_mutable)(
      em::CloudPolicySettings& policy);
};
extern const std::array<BooleanPolicyAccess, 12> kBooleanPolicyAccess;

// Read/write access to the protobufs of all supported integer user policies.
struct IntegerPolicyAccess {
  const char* policy_key;
  bool per_profile;
  bool (*has_proto)(const em::CloudPolicySettings& policy);
  const em::IntegerPolicyProto& (*get_proto)(
      const em::CloudPolicySettings& policy);
  em::IntegerPolicyProto* (*get_proto_mutable)(
      em::CloudPolicySettings& policy);
};
extern const std::array<IntegerPolicyAccess, 1> kIntegerPolicyAccess;

// Read/write access to the protobufs of all supported string user policies.
struct StringPolicyAccess {
  const char* policy_key;
  bool per_profile;
  bool (*has_proto)(const em::CloudPolicySettings& policy);
  const em::StringPolicyProto& (*get_proto)(
      const em::CloudPolicySettings& policy);
  em::StringPolicyProto* (*get_proto_mutable)(
      em::CloudPolicySettings& policy);
  const StringPolicyType type;
};
extern const std::array<StringPolicyAccess, 6> kStringPolicyAccess;

// Read/write access to the protobufs of all supported stringlist user policies.
struct StringListPolicyAccess {
  const char* policy_key;
  bool per_profile;
  bool (*has_proto)(const em::CloudPolicySettings& policy);
  const em::StringListPolicyProto& (*get_proto)(
      const em::CloudPolicySettings& policy);
  em::StringListPolicyProto* (*get_proto_mutable)(
      em::CloudPolicySettings& policy);
};
extern const std::array<StringListPolicyAccess, 1> kStringListPolicyAccess;

constexpr int64_t kDevicePolicyExternalDataResourceCacheSize = 0;

}  // namespace policy::test

#endif  // COMPONENTS_POLICY_POLICY_CONSTANTS_MUTABLE_H_
'''

POLICY_CONSTANTS_HEADER_WIN_ONLY_PART = '''
// The windows registry path where Chrome policy configuration resides.
extern const wchar_t kRegistryChromePolicyKey[];'''

EXPECTED_POLICY_CONSTANTS_SOURCE = '''\
#include "components/policy/policy_constants.h"

#include <algorithm>
#include <climits>
#include <iterator>
#include <memory>

#include "base/check_op.h"
#include "base/values.h"
#include "build/branding_buildflags.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/core/common/schema_internal.h"
#include "components/policy/proto/cloud_policy.pb.h"
#include "components/policy/risk_tag.h"

namespace policy {

[[maybe_unused]] const PolicyDetails kChromePolicyDetails[] = {
// is_deprecated, is_future, supports_dynamic_refresh, scope source_restriction id,
// max_external_data_size,
// risk tags, uses_local_state_and_profile_prefs
  // ExampleStringPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,          1,                     0, {  }, false },
  // ExampleBoolPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,          2,                     0, {  }, false },
  // ExampleBoolMergeMetapolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,          3,                     0, {  }, false },
  // ExampleBoolPrecedenceMetapolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,          4,                     0, {  }, false },
  // CloudOnlyPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionCloudOnly,     5,                     0, {  }, false },
  // CloudManagementEnrollmentToken
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,          6,                     0, {  }, false },
  // ExampleConflictingPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,         10,                     0, {  }, true },
  // ChunkZeroLastFieldBooleanPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       1040,                     0, {  }, false },
  // ChunkOneFirstFieldBooleanPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       1041,                     0, {  }, false },
  // ChunkOneLastFieldBooleanPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       1840,                     0, {  }, false },
  // ChunkTwoFirstFieldStringPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       1841,                     0, {  }, false },
  // ChunkTwoLastFieldStringPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       2640,                     0, {  }, false },
  // SensitivePolicyForMultiplePlatforms
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       2643,                     0, {  }, false },
  // SensitivePolicyForChromeOSOnly
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       2644,                     0, {  }, false },
  // SensitivePolicyForChromeOSFuture
  { false,        true,     true,            kBrowser,        kSourceRestrictionNone,       2646,                     0, {  }, false },
  // SensitivePolicyForChromeOSDeprecated
  { true,         false,    true,            kBrowser,        kSourceRestrictionNone,       2647,                     0, {  }, false },
  // ExampleIntPolicy
  { false,        false,    true,            kProfile,        kSourceRestrictionNone,       2648,                     0, {  }, false },
  // ExampleListPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       2649,                     0, {  }, false },
  // ExampleDictPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       2650,                     0, {  }, false },
  // ExampleExternalPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       2651,                     0, {  }, false },
  // ExampleDeviceOnlyPolicy
  { false,        false,    true,            kDevice,         kSourceRestrictionNone,       2652,                     0, {  }, false },
};

const char* const kSensitivePolicies[] = {
    key::kSensitivePolicyForChromeOSDeprecated,
    key::kSensitivePolicyForChromeOSFuture,
    key::kSensitivePolicyForChromeOSOnly,
    key::kSensitivePolicyForMultiplePlatforms,
};

base::span<const char* const> GetSensitivePolicies() {
  return kSensitivePolicies;
}

const internal::SchemaNode kSchemas[] = {
//  Type                           Extra  IsSensitiveValue HasSensitiveChildren
  { base::Value::Type::DICT,           2, false,           false },  // root node
  { base::Value::Type::BOOLEAN,       -1, false,           false },  // simple type: boolean
  { base::Value::Type::STRING,        -1, false,           false },  // simple type: string
  { base::Value::Type::DICT,           0, false,           false },  // ExampleDictPolicy
  { base::Value::Type::DICT,           1, false,           false },  // ExampleExternalPolicy
  { base::Value::Type::INTEGER,       -1, false,           false },  // simple type: integer
  { base::Value::Type::LIST,           2, false,           false },
};

const internal::PropertyNode kPropertyNodes[] = {
//  Property                                                             Schema
  { "hash",                                                               2 },
  { "url",                                                                2 },
  { key::kChunkOneFirstFieldBooleanPolicy,                                1 },
  { key::kChunkOneLastFieldBooleanPolicy,                                 1 },
  { key::kChunkTwoFirstFieldStringPolicy,                                 2 },
  { key::kChunkTwoLastFieldStringPolicy,                                  2 },
  { key::kChunkZeroLastFieldBooleanPolicy,                                1 },
  { key::kCloudManagementEnrollmentToken,                                 2 },
  { key::kCloudOnlyPolicy,                                                1 },
  { key::kExampleBoolMergeMetapolicy,                                     1 },
  { key::kExampleBoolPolicy,                                              1 },
  { key::kExampleBoolPrecedenceMetapolicy,                                1 },
  { key::kExampleConflictingPolicy,                                       1 },
  { key::kExampleDeviceOnlyPolicy,                                        1 },
  { key::kExampleDictPolicy,                                              3 },
  { key::kExampleExternalPolicy,                                          4 },
  { key::kExampleIntPolicy,                                               5 },
  { key::kExampleListPolicy,                                              6 },
  { key::kExampleStringPolicy,                                            2 },
  { key::kSensitivePolicyForChromeOSDeprecated,                           1 },
  { key::kSensitivePolicyForChromeOSFuture,                               1 },
  { key::kSensitivePolicyForChromeOSOnly,                                 1 },
  { key::kSensitivePolicyForMultiplePlatforms,                            1 },
};

const internal::PropertiesNode kProperties[] = {
//  Begin    End  PatternEnd  RequiredBegin  RequiredEnd  Additional CaseInsensitiveLookupBegin CaseInsensitiveLookupEnd
  {     0,     0,     0,     0,          0,    -1,     0,     0 },  // ExampleDictPolicy
  {     0,     2,     2,     0,          0,    -1,     0,     2 },  // ExampleExternalPolicy
  {     2,    23,    23,     0,          0,    -1,     2,    23 },  // root node
};

const int16_t kCaseInsensitiveLookup[] = {
  0,
  1,
  2,
  3,
  4,
  5,
  6,
  7,
  8,
  9,
  10,
  11,
  12,
  13,
  14,
  15,
  16,
  17,
  18,
  19,
  20,
  21,
  22,
};

const internal::SchemaData* GetChromeSchemaData() {
  static const internal::SchemaData kChromeSchemaData = {
    kSchemas,
    kPropertyNodes,
    kProperties,
  nullptr,
  nullptr,
  nullptr,
  nullptr,
    kCaseInsensitiveLookup,
    -1,  // validation_schema root index
  };

  return &kChromeSchemaData;
}


namespace {
bool CompareKeys(const internal::PropertyNode& node,
                 const std::string& key) {
  return node.key < key;
}

}  // namespace
%(windows_only_part)s
#if BUILDFLAG(IS_CHROMEOS)
void SetEnterpriseUsersProfileDefaults(PolicyMap* policy_map) {

}

void SetEnterpriseUsersSystemWideDefaults(PolicyMap* policy_map) {

}

void SetEnterpriseUsersDefaults(PolicyMap* policy_map) {
  SetEnterpriseUsersProfileDefaults(policy_map);
  SetEnterpriseUsersSystemWideDefaults(policy_map);
}
#endif

const PolicyDetails* GetChromePolicyDetails(const std::string& policy) {
  // First index in kPropertyNodes of the Chrome policies.
  static constexpr int begin_index = 2;
  // One-past-the-end of the Chrome policies in kPropertyNodes.
  static constexpr int end_index = 23;
  const internal::PropertyNode* begin =
     kPropertyNodes + begin_index;
  const internal::PropertyNode* end = kPropertyNodes + end_index;
  const internal::PropertyNode* it =
      std::lower_bound(begin, end, policy, CompareKeys);
  if (it == end || it->key != policy)
    return nullptr;
  // This relies on kPropertyNodes from begin_index to end_index
  // having exactly the same policies (and in the same order) as
  // kChromePolicyDetails, so that binary searching on the first
  // gets the same results as a binary search on the second would.
  // However, kPropertyNodes has the policy names and
  // kChromePolicyDetails doesn't, so we obtain the index into
  // the second array by searching the first to avoid duplicating
  // the policy name pointers.
  // Offsetting |it| from |begin| here obtains the index we're
  // looking for.
  size_t index = it - begin;
  CHECK_LT(index, std::size(kChromePolicyDetails));
  return kChromePolicyDetails + index;
}

namespace key {

const char kExampleStringPolicy[] = "ExampleStringPolicy";
const char kExampleBoolPolicy[] = "ExampleBoolPolicy";
const char kExampleBoolMergeMetapolicy[] = "ExampleBoolMergeMetapolicy";
const char kExampleBoolPrecedenceMetapolicy[] = "ExampleBoolPrecedenceMetapolicy";
const char kCloudOnlyPolicy[] = "CloudOnlyPolicy";
const char kCloudManagementEnrollmentToken[] = "CloudManagementEnrollmentToken";
const char kExampleConflictingPolicy[] = "ExampleConflictingPolicy";
const char kChunkZeroLastFieldBooleanPolicy[] = "ChunkZeroLastFieldBooleanPolicy";
const char kChunkOneFirstFieldBooleanPolicy[] = "ChunkOneFirstFieldBooleanPolicy";
const char kChunkOneLastFieldBooleanPolicy[] = "ChunkOneLastFieldBooleanPolicy";
const char kChunkTwoFirstFieldStringPolicy[] = "ChunkTwoFirstFieldStringPolicy";
const char kChunkTwoLastFieldStringPolicy[] = "ChunkTwoLastFieldStringPolicy";
const char kSensitivePolicyForMultiplePlatforms[] = "SensitivePolicyForMultiplePlatforms";
const char kSensitivePolicyForChromeOSOnly[] = "SensitivePolicyForChromeOSOnly";
const char kSensitivePolicyForChromeOSFuture[] = "SensitivePolicyForChromeOSFuture";
const char kSensitivePolicyForChromeOSDeprecated[] = "SensitivePolicyForChromeOSDeprecated";
const char kExampleIntPolicy[] = "ExampleIntPolicy";
const char kExampleListPolicy[] = "ExampleListPolicy";
const char kExampleDictPolicy[] = "ExampleDictPolicy";
const char kExampleExternalPolicy[] = "ExampleExternalPolicy";
const char kExampleDeviceOnlyPolicy[] = "ExampleDeviceOnlyPolicy";

}  // namespace key

namespace group {


namespace {


}  // namespace

}  // namespace group

const AtomicGroup kPolicyAtomicGroupMappings[] = {
};

const size_t kPolicyAtomicGroupMappingsLength = 0;

namespace metapolicy {

const char* const kMerge[1] = {
  key::kExampleBoolMergeMetapolicy,
};

const char* const kPrecedence[1] = {
  key::kExampleBoolPrecedenceMetapolicy,
};

}  // namespace metapolicy

const std::array<BooleanPolicyAccess, 12> kBooleanPolicyAccess {{
  {key::kExampleBoolPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_exampleboolpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.exampleboolpolicy();
   }
  },
  {key::kExampleBoolMergeMetapolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_exampleboolmergemetapolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.exampleboolmergemetapolicy();
   }
  },
  {key::kExampleBoolPrecedenceMetapolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_exampleboolprecedencemetapolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.exampleboolprecedencemetapolicy();
   }
  },
  {key::kCloudOnlyPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_cloudonlypolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.cloudonlypolicy();
   }
  },
  {key::kExampleConflictingPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_exampleconflictingpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.exampleconflictingpolicy();
   }
  },
  {key::kChunkZeroLastFieldBooleanPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_chunkzerolastfieldbooleanpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.chunkzerolastfieldbooleanpolicy();
   }
  },
  {key::kChunkOneFirstFieldBooleanPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto1() &&
              policy.subproto1().has_chunkonefirstfieldbooleanpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.subproto1().chunkonefirstfieldbooleanpolicy();
   }
  },
  {key::kChunkOneLastFieldBooleanPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto1() &&
              policy.subproto1().has_chunkonelastfieldbooleanpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.subproto1().chunkonelastfieldbooleanpolicy();
   }
  },
  {key::kSensitivePolicyForMultiplePlatforms,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_sensitivepolicyformultipleplatforms();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.subproto3().sensitivepolicyformultipleplatforms();
   }
  },
  {key::kSensitivePolicyForChromeOSOnly,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_sensitivepolicyforchromeosonly();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.subproto3().sensitivepolicyforchromeosonly();
   }
  },
  {key::kSensitivePolicyForChromeOSFuture,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_sensitivepolicyforchromeosfuture();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.subproto3().sensitivepolicyforchromeosfuture();
   }
  },
  {key::kSensitivePolicyForChromeOSDeprecated,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_sensitivepolicyforchromeosdeprecated();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.subproto3().sensitivepolicyforchromeosdeprecated();
   }
  },
}};

const std::array<IntegerPolicyAccess, 1> kIntegerPolicyAccess {{
  {key::kExampleIntPolicy,
   true,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_exampleintpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::IntegerPolicyProto& {
     return policy.subproto3().exampleintpolicy();
   }
  },
}};

const std::array<StringPolicyAccess, 6> kStringPolicyAccess {{
  {key::kExampleStringPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_examplestringpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::StringPolicyProto& {
     return policy.examplestringpolicy();
   },
   StringPolicyType::STRING
  },
  {key::kCloudManagementEnrollmentToken,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_cloudmanagementenrollmenttoken();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::StringPolicyProto& {
     return policy.cloudmanagementenrollmenttoken();
   },
   StringPolicyType::STRING
  },
  {key::kChunkTwoFirstFieldStringPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto2() &&
              policy.subproto2().has_chunktwofirstfieldstringpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::StringPolicyProto& {
     return policy.subproto2().chunktwofirstfieldstringpolicy();
   },
   StringPolicyType::STRING
  },
  {key::kChunkTwoLastFieldStringPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto2() &&
              policy.subproto2().has_chunktwolastfieldstringpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::StringPolicyProto& {
     return policy.subproto2().chunktwolastfieldstringpolicy();
   },
   StringPolicyType::STRING
  },
  {key::kExampleDictPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_exampledictpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::StringPolicyProto& {
     return policy.subproto3().exampledictpolicy();
   },
   StringPolicyType::JSON
  },
  {key::kExampleExternalPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_exampleexternalpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::StringPolicyProto& {
     return policy.subproto3().exampleexternalpolicy();
   },
   StringPolicyType::EXTERNAL
  },
}};

const std::array<StringListPolicyAccess, 1> kStringListPolicyAccess {{
  {key::kExampleListPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_examplelistpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::StringListPolicyProto& {
     return policy.subproto3().examplelistpolicy();
   }
  },
}};

constexpr CloudPolicyFieldDescriptor kCloudPolicyFieldDescriptors[] = {
  {3, 18, 0, 2, 0},  // ExampleStringPolicy
  {4, 10, 0, 0, 0},  // ExampleBoolPolicy
  {5, 9, 0, 0, 0},  // ExampleBoolMergeMetapolicy
  {6, 11, 0, 0, 0},  // ExampleBoolPrecedenceMetapolicy
  {7, 8, 0, 0, 0},  // CloudOnlyPolicy
  {8, 7, 0, 2, 0},  // CloudManagementEnrollmentToken
  {12, 12, 0, 0, 0},  // ExampleConflictingPolicy
  {1042, 6, 0, 0, 0},  // ChunkZeroLastFieldBooleanPolicy
  {1, 2, 1, 0, 0},  // ChunkOneFirstFieldBooleanPolicy
  {800, 3, 1, 0, 0},  // ChunkOneLastFieldBooleanPolicy
  {1, 4, 2, 2, 0},  // ChunkTwoFirstFieldStringPolicy
  {800, 5, 2, 2, 0},  // ChunkTwoLastFieldStringPolicy
  {3, 22, 3, 0, 0},  // SensitivePolicyForMultiplePlatforms
  {4, 21, 3, 0, 0},  // SensitivePolicyForChromeOSOnly
  {6, 20, 3, 0, 0},  // SensitivePolicyForChromeOSFuture
  {7, 19, 3, 0, 0},  // SensitivePolicyForChromeOSDeprecated
  {8, 16, 3, 1, 1},  // ExampleIntPolicy
  {9, 17, 3, 5, 0},  // ExampleListPolicy
  {10, 14, 3, 3, 0},  // ExampleDictPolicy
  {11, 15, 3, 4, 0},  // ExampleExternalPolicy
};

base::span<const CloudPolicyFieldDescriptor> GetCloudPolicyFieldDescriptors() {
  return kCloudPolicyFieldDescriptors;
}

const char* GetCloudPolicyFieldName(
    const CloudPolicyFieldDescriptor& descriptor) {
  CHECK_LT(descriptor.property_node_index, std::size(kPropertyNodes));
  return kPropertyNodes[descriptor.property_node_index].key;
}


}  // namespace policy
'''

EXPECTED_POLICY_CONSTANTS_SOURCE_MUTABLE = '''\
#include "components/policy/policy_constants_mutable.h"

#include <algorithm>
#include <climits>
#include <iterator>
#include <memory>

#include "base/check_op.h"
#include "base/values.h"
#include "build/branding_buildflags.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/core/common/schema_internal.h"
#include "components/policy/proto/cloud_policy.pb.h"
#include "components/policy/risk_tag.h"

namespace policy::test {

namespace internal = ::policy::internal;

[[maybe_unused]] const PolicyDetails kChromePolicyDetails[] = {
// is_deprecated, is_future, supports_dynamic_refresh, scope source_restriction id,
// max_external_data_size,
// risk tags, uses_local_state_and_profile_prefs
  // ExampleStringPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,          1,                     0, {  }, false },
  // ExampleBoolPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,          2,                     0, {  }, false },
  // ExampleBoolMergeMetapolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,          3,                     0, {  }, false },
  // ExampleBoolPrecedenceMetapolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,          4,                     0, {  }, false },
  // CloudOnlyPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionCloudOnly,     5,                     0, {  }, false },
  // CloudManagementEnrollmentToken
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,          6,                     0, {  }, false },
  // ExampleConflictingPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,         10,                     0, {  }, true },
  // ChunkZeroLastFieldBooleanPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       1040,                     0, {  }, false },
  // ChunkOneFirstFieldBooleanPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       1041,                     0, {  }, false },
  // ChunkOneLastFieldBooleanPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       1840,                     0, {  }, false },
  // ChunkTwoFirstFieldStringPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       1841,                     0, {  }, false },
  // ChunkTwoLastFieldStringPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       2640,                     0, {  }, false },
  // SensitivePolicyForMultiplePlatforms
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       2643,                     0, {  }, false },
  // SensitivePolicyForChromeOSOnly
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       2644,                     0, {  }, false },
  // SensitivePolicyForChromeOSFuture
  { false,        true,     true,            kBrowser,        kSourceRestrictionNone,       2646,                     0, {  }, false },
  // SensitivePolicyForChromeOSDeprecated
  { true,         false,    true,            kBrowser,        kSourceRestrictionNone,       2647,                     0, {  }, false },
  // ExampleIntPolicy
  { false,        false,    true,            kProfile,        kSourceRestrictionNone,       2648,                     0, {  }, false },
  // ExampleListPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       2649,                     0, {  }, false },
  // ExampleDictPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       2650,                     0, {  }, false },
  // ExampleExternalPolicy
  { false,        false,    true,            kBrowser,        kSourceRestrictionNone,       2651,                     0, {  }, false },
  // ExampleDeviceOnlyPolicy
  { false,        false,    true,            kDevice,         kSourceRestrictionNone,       2652,                     0, {  }, false },
};

const char* const kSensitivePolicies[] = {
    key::kSensitivePolicyForChromeOSDeprecated,
    key::kSensitivePolicyForChromeOSFuture,
    key::kSensitivePolicyForChromeOSOnly,
    key::kSensitivePolicyForMultiplePlatforms,
};

base::span<const char* const> GetSensitivePolicies() {
  return kSensitivePolicies;
}

const internal::SchemaNode kSchemas[] = {
//  Type                           Extra  IsSensitiveValue HasSensitiveChildren
  { base::Value::Type::DICT,           2, false,           false },  // root node
  { base::Value::Type::BOOLEAN,       -1, false,           false },  // simple type: boolean
  { base::Value::Type::STRING,        -1, false,           false },  // simple type: string
  { base::Value::Type::DICT,           0, false,           false },  // ExampleDictPolicy
  { base::Value::Type::DICT,           1, false,           false },  // ExampleExternalPolicy
  { base::Value::Type::INTEGER,       -1, false,           false },  // simple type: integer
  { base::Value::Type::LIST,           2, false,           false },
};

const internal::PropertyNode kPropertyNodes[] = {
//  Property                                                             Schema
  { "hash",                                                               2 },
  { "url",                                                                2 },
  { key::kChunkOneFirstFieldBooleanPolicy,                                1 },
  { key::kChunkOneLastFieldBooleanPolicy,                                 1 },
  { key::kChunkTwoFirstFieldStringPolicy,                                 2 },
  { key::kChunkTwoLastFieldStringPolicy,                                  2 },
  { key::kChunkZeroLastFieldBooleanPolicy,                                1 },
  { key::kCloudManagementEnrollmentToken,                                 2 },
  { key::kCloudOnlyPolicy,                                                1 },
  { key::kExampleBoolMergeMetapolicy,                                     1 },
  { key::kExampleBoolPolicy,                                              1 },
  { key::kExampleBoolPrecedenceMetapolicy,                                1 },
  { key::kExampleConflictingPolicy,                                       1 },
  { key::kExampleDeviceOnlyPolicy,                                        1 },
  { key::kExampleDictPolicy,                                              3 },
  { key::kExampleExternalPolicy,                                          4 },
  { key::kExampleIntPolicy,                                               5 },
  { key::kExampleListPolicy,                                              6 },
  { key::kExampleStringPolicy,                                            2 },
  { key::kSensitivePolicyForChromeOSDeprecated,                           1 },
  { key::kSensitivePolicyForChromeOSFuture,                               1 },
  { key::kSensitivePolicyForChromeOSOnly,                                 1 },
  { key::kSensitivePolicyForMultiplePlatforms,                            1 },
};

const internal::PropertiesNode kProperties[] = {
//  Begin    End  PatternEnd  RequiredBegin  RequiredEnd  Additional CaseInsensitiveLookupBegin CaseInsensitiveLookupEnd
  {     0,     0,     0,     0,          0,    -1,     0,     0 },  // ExampleDictPolicy
  {     0,     2,     2,     0,          0,    -1,     0,     2 },  // ExampleExternalPolicy
  {     2,    23,    23,     0,          0,    -1,     2,    23 },  // root node
};

const int16_t kCaseInsensitiveLookup[] = {
  0,
  1,
  2,
  3,
  4,
  5,
  6,
  7,
  8,
  9,
  10,
  11,
  12,
  13,
  14,
  15,
  16,
  17,
  18,
  19,
  20,
  21,
  22,
};

const internal::SchemaData* GetChromeSchemaData() {
  static const internal::SchemaData kChromeSchemaData = {
    kSchemas,
    kPropertyNodes,
    kProperties,
  nullptr,
  nullptr,
  nullptr,
  nullptr,
    kCaseInsensitiveLookup,
    -1,  // validation_schema root index
  };

  return &kChromeSchemaData;
}


namespace {
bool CompareKeys(const internal::PropertyNode& node,
                 const std::string& key) {
  return node.key < key;
}

}  // namespace
%(windows_only_part)s
#if BUILDFLAG(IS_CHROMEOS)
void SetEnterpriseUsersProfileDefaults(PolicyMap* policy_map) {

}

void SetEnterpriseUsersSystemWideDefaults(PolicyMap* policy_map) {

}

void SetEnterpriseUsersDefaults(PolicyMap* policy_map) {
  SetEnterpriseUsersProfileDefaults(policy_map);
  SetEnterpriseUsersSystemWideDefaults(policy_map);
}
#endif

const PolicyDetails* GetChromePolicyDetails(const std::string& policy) {
  // First index in kPropertyNodes of the Chrome policies.
  static constexpr int begin_index = 2;
  // One-past-the-end of the Chrome policies in kPropertyNodes.
  static constexpr int end_index = 23;
  const internal::PropertyNode* begin =
     kPropertyNodes + begin_index;
  const internal::PropertyNode* end = kPropertyNodes + end_index;
  const internal::PropertyNode* it =
      std::lower_bound(begin, end, policy, CompareKeys);
  if (it == end || it->key != policy)
    return nullptr;
  // This relies on kPropertyNodes from begin_index to end_index
  // having exactly the same policies (and in the same order) as
  // kChromePolicyDetails, so that binary searching on the first
  // gets the same results as a binary search on the second would.
  // However, kPropertyNodes has the policy names and
  // kChromePolicyDetails doesn't, so we obtain the index into
  // the second array by searching the first to avoid duplicating
  // the policy name pointers.
  // Offsetting |it| from |begin| here obtains the index we're
  // looking for.
  size_t index = it - begin;
  CHECK_LT(index, std::size(kChromePolicyDetails));
  return kChromePolicyDetails + index;
}

namespace key {

const char kExampleStringPolicy[] = "ExampleStringPolicy";
const char kExampleBoolPolicy[] = "ExampleBoolPolicy";
const char kExampleBoolMergeMetapolicy[] = "ExampleBoolMergeMetapolicy";
const char kExampleBoolPrecedenceMetapolicy[] = "ExampleBoolPrecedenceMetapolicy";
const char kCloudOnlyPolicy[] = "CloudOnlyPolicy";
const char kCloudManagementEnrollmentToken[] = "CloudManagementEnrollmentToken";
const char kExampleConflictingPolicy[] = "ExampleConflictingPolicy";
const char kChunkZeroLastFieldBooleanPolicy[] = "ChunkZeroLastFieldBooleanPolicy";
const char kChunkOneFirstFieldBooleanPolicy[] = "ChunkOneFirstFieldBooleanPolicy";
const char kChunkOneLastFieldBooleanPolicy[] = "ChunkOneLastFieldBooleanPolicy";
const char kChunkTwoFirstFieldStringPolicy[] = "ChunkTwoFirstFieldStringPolicy";
const char kChunkTwoLastFieldStringPolicy[] = "ChunkTwoLastFieldStringPolicy";
const char kSensitivePolicyForMultiplePlatforms[] = "SensitivePolicyForMultiplePlatforms";
const char kSensitivePolicyForChromeOSOnly[] = "SensitivePolicyForChromeOSOnly";
const char kSensitivePolicyForChromeOSFuture[] = "SensitivePolicyForChromeOSFuture";
const char kSensitivePolicyForChromeOSDeprecated[] = "SensitivePolicyForChromeOSDeprecated";
const char kExampleIntPolicy[] = "ExampleIntPolicy";
const char kExampleListPolicy[] = "ExampleListPolicy";
const char kExampleDictPolicy[] = "ExampleDictPolicy";
const char kExampleExternalPolicy[] = "ExampleExternalPolicy";
const char kExampleDeviceOnlyPolicy[] = "ExampleDeviceOnlyPolicy";

}  // namespace key

namespace group {


namespace {


}  // namespace

}  // namespace group

const AtomicGroup kPolicyAtomicGroupMappings[] = {
};

const size_t kPolicyAtomicGroupMappingsLength = 0;

namespace metapolicy {

const char* const kMerge[1] = {
  key::kExampleBoolMergeMetapolicy,
};

const char* const kPrecedence[1] = {
  key::kExampleBoolPrecedenceMetapolicy,
};

}  // namespace metapolicy

const std::array<BooleanPolicyAccess, 12> kBooleanPolicyAccess {{
  {key::kExampleBoolPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_exampleboolpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.exampleboolpolicy();
   },
   [](em::CloudPolicySettings& policy)
       -> em::BooleanPolicyProto* {
     return policy.mutable_exampleboolpolicy();
   }
  },
  {key::kExampleBoolMergeMetapolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_exampleboolmergemetapolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.exampleboolmergemetapolicy();
   },
   [](em::CloudPolicySettings& policy)
       -> em::BooleanPolicyProto* {
     return policy.mutable_exampleboolmergemetapolicy();
   }
  },
  {key::kExampleBoolPrecedenceMetapolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_exampleboolprecedencemetapolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.exampleboolprecedencemetapolicy();
   },
   [](em::CloudPolicySettings& policy)
       -> em::BooleanPolicyProto* {
     return policy.mutable_exampleboolprecedencemetapolicy();
   }
  },
  {key::kCloudOnlyPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_cloudonlypolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.cloudonlypolicy();
   },
   [](em::CloudPolicySettings& policy)
       -> em::BooleanPolicyProto* {
     return policy.mutable_cloudonlypolicy();
   }
  },
  {key::kExampleConflictingPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_exampleconflictingpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.exampleconflictingpolicy();
   },
   [](em::CloudPolicySettings& policy)
       -> em::BooleanPolicyProto* {
     return policy.mutable_exampleconflictingpolicy();
   }
  },
  {key::kChunkZeroLastFieldBooleanPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_chunkzerolastfieldbooleanpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.chunkzerolastfieldbooleanpolicy();
   },
   [](em::CloudPolicySettings& policy)
       -> em::BooleanPolicyProto* {
     return policy.mutable_chunkzerolastfieldbooleanpolicy();
   }
  },
  {key::kChunkOneFirstFieldBooleanPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto1() &&
              policy.subproto1().has_chunkonefirstfieldbooleanpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.subproto1().chunkonefirstfieldbooleanpolicy();
   },
   [](em::CloudPolicySettings& policy)
       -> em::BooleanPolicyProto* {
     return policy.mutable_subproto1()->mutable_chunkonefirstfieldbooleanpolicy();
   }
  },
  {key::kChunkOneLastFieldBooleanPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto1() &&
              policy.subproto1().has_chunkonelastfieldbooleanpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.subproto1().chunkonelastfieldbooleanpolicy();
   },
   [](em::CloudPolicySettings& policy)
       -> em::BooleanPolicyProto* {
     return policy.mutable_subproto1()->mutable_chunkonelastfieldbooleanpolicy();
   }
  },
  {key::kSensitivePolicyForMultiplePlatforms,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_sensitivepolicyformultipleplatforms();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.subproto3().sensitivepolicyformultipleplatforms();
   },
   [](em::CloudPolicySettings& policy)
       -> em::BooleanPolicyProto* {
     return policy.mutable_subproto3()->mutable_sensitivepolicyformultipleplatforms();
   }
  },
  {key::kSensitivePolicyForChromeOSOnly,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_sensitivepolicyforchromeosonly();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.subproto3().sensitivepolicyforchromeosonly();
   },
   [](em::CloudPolicySettings& policy)
       -> em::BooleanPolicyProto* {
     return policy.mutable_subproto3()->mutable_sensitivepolicyforchromeosonly();
   }
  },
  {key::kSensitivePolicyForChromeOSFuture,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_sensitivepolicyforchromeosfuture();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.subproto3().sensitivepolicyforchromeosfuture();
   },
   [](em::CloudPolicySettings& policy)
       -> em::BooleanPolicyProto* {
     return policy.mutable_subproto3()->mutable_sensitivepolicyforchromeosfuture();
   }
  },
  {key::kSensitivePolicyForChromeOSDeprecated,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_sensitivepolicyforchromeosdeprecated();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::BooleanPolicyProto& {
     return policy.subproto3().sensitivepolicyforchromeosdeprecated();
   },
   [](em::CloudPolicySettings& policy)
       -> em::BooleanPolicyProto* {
     return policy.mutable_subproto3()->mutable_sensitivepolicyforchromeosdeprecated();
   }
  },
}};

const std::array<IntegerPolicyAccess, 1> kIntegerPolicyAccess {{
  {key::kExampleIntPolicy,
   true,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_exampleintpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::IntegerPolicyProto& {
     return policy.subproto3().exampleintpolicy();
   },
   [](em::CloudPolicySettings& policy)
       -> em::IntegerPolicyProto* {
     return policy.mutable_subproto3()->mutable_exampleintpolicy();
   }
  },
}};

const std::array<StringPolicyAccess, 6> kStringPolicyAccess {{
  {key::kExampleStringPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_examplestringpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::StringPolicyProto& {
     return policy.examplestringpolicy();
   },
   [](em::CloudPolicySettings& policy)
       -> em::StringPolicyProto* {
     return policy.mutable_examplestringpolicy();
   },
   StringPolicyType::STRING
  },
  {key::kCloudManagementEnrollmentToken,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_cloudmanagementenrollmenttoken();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::StringPolicyProto& {
     return policy.cloudmanagementenrollmenttoken();
   },
   [](em::CloudPolicySettings& policy)
       -> em::StringPolicyProto* {
     return policy.mutable_cloudmanagementenrollmenttoken();
   },
   StringPolicyType::STRING
  },
  {key::kChunkTwoFirstFieldStringPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto2() &&
              policy.subproto2().has_chunktwofirstfieldstringpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::StringPolicyProto& {
     return policy.subproto2().chunktwofirstfieldstringpolicy();
   },
   [](em::CloudPolicySettings& policy)
       -> em::StringPolicyProto* {
     return policy.mutable_subproto2()->mutable_chunktwofirstfieldstringpolicy();
   },
   StringPolicyType::STRING
  },
  {key::kChunkTwoLastFieldStringPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto2() &&
              policy.subproto2().has_chunktwolastfieldstringpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::StringPolicyProto& {
     return policy.subproto2().chunktwolastfieldstringpolicy();
   },
   [](em::CloudPolicySettings& policy)
       -> em::StringPolicyProto* {
     return policy.mutable_subproto2()->mutable_chunktwolastfieldstringpolicy();
   },
   StringPolicyType::STRING
  },
  {key::kExampleDictPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_exampledictpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::StringPolicyProto& {
     return policy.subproto3().exampledictpolicy();
   },
   [](em::CloudPolicySettings& policy)
       -> em::StringPolicyProto* {
     return policy.mutable_subproto3()->mutable_exampledictpolicy();
   },
   StringPolicyType::JSON
  },
  {key::kExampleExternalPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_exampleexternalpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::StringPolicyProto& {
     return policy.subproto3().exampleexternalpolicy();
   },
   [](em::CloudPolicySettings& policy)
       -> em::StringPolicyProto* {
     return policy.mutable_subproto3()->mutable_exampleexternalpolicy();
   },
   StringPolicyType::EXTERNAL
  },
}};

const std::array<StringListPolicyAccess, 1> kStringListPolicyAccess {{
  {key::kExampleListPolicy,
   false,
   [](const em::CloudPolicySettings& policy) {
     return policy.has_subproto3() &&
              policy.subproto3().has_examplelistpolicy();
   },
   [](const em::CloudPolicySettings& policy)
       -> const em::StringListPolicyProto& {
     return policy.subproto3().examplelistpolicy();
   },
   [](em::CloudPolicySettings& policy)
       -> em::StringListPolicyProto* {
     return policy.mutable_subproto3()->mutable_examplelistpolicy();
   }
  },
}};


}  // namespace policy::test
'''

POLICY_CONSTANTS_SOURCE_WIN_ONLY_PART = '''
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
const wchar_t kRegistryChromePolicyKey[] = L"SOFTWARE\\\\Policies\\\\Google\\\\Chrome";
#elif BUILDFLAG(GOOGLE_CHROME_FOR_TESTING_BRANDING)
const wchar_t kRegistryChromePolicyKey[] = L"SOFTWARE\\\\Policies\\\\Google\\\\Chrome for Testing";
#else
const wchar_t kRegistryChromePolicyKey[] = L"SOFTWARE\\\\Policies\\\\Chromium";
#endif
'''

EXPECTED_CROS_POLICY_CONSTANTS_HEADER = '''
#ifndef __BINDINGS_POLICY_CONSTANTS_H_
#define __BINDINGS_POLICY_CONSTANTS_H_

#include <array>

namespace enterprise_management {
class CloudPolicySettings;
class BooleanPolicyProto;
class IntegerPolicyProto;
class StringPolicyProto;
class StringListPolicyProto;
}  // namespace enterprise_management

namespace policy {

// Registry key names for user and device policies.
namespace key {

extern const char kExampleStringPolicy[];
extern const char kExampleBoolPolicy[];
extern const char kExampleBoolMergeMetapolicy[];
extern const char kExampleBoolPrecedenceMetapolicy[];
extern const char kCloudOnlyPolicy[];
extern const char kCloudManagementEnrollmentToken[];
extern const char kExampleConflictingPolicy[];
extern const char kChunkZeroLastFieldBooleanPolicy[];
extern const char kChunkOneFirstFieldBooleanPolicy[];
extern const char kChunkOneLastFieldBooleanPolicy[];
extern const char kChunkTwoFirstFieldStringPolicy[];
extern const char kChunkTwoLastFieldStringPolicy[];

}  // namespace key

// NULL-terminated list of device policy registry key names.
extern const char* kDevicePolicyKeys[];

// Access to the mutable protobuf function of all supported boolean user
// policies.
struct BooleanPolicyAccess {
  const char* policy_key;
  bool per_profile;
  enterprise_management::BooleanPolicyProto* (*mutable_proto_ptr)(
      enterprise_management::CloudPolicySettings* policy);
};
extern const std::array<BooleanPolicyAccess, 7> kBooleanPolicyAccess;

// Access to the mutable protobuf function of all supported integer user
// policies.
struct IntegerPolicyAccess {
  const char* policy_key;
  bool per_profile;
  enterprise_management::IntegerPolicyProto* (*mutable_proto_ptr)(
      enterprise_management::CloudPolicySettings* policy);
};
extern const std::array<IntegerPolicyAccess, 0> kIntegerPolicyAccess;

// Access to the mutable protobuf function of all supported string user
// policies.
struct StringPolicyAccess {
  const char* policy_key;
  bool per_profile;
  enterprise_management::StringPolicyProto* (*mutable_proto_ptr)(
      enterprise_management::CloudPolicySettings* policy);
};
extern const std::array<StringPolicyAccess, 4> kStringPolicyAccess;

// Access to the mutable protobuf function of all supported stringlist user
// policies.
struct StringListPolicyAccess {
  const char* policy_key;
  bool per_profile;
  enterprise_management::StringListPolicyProto* (*mutable_proto_ptr)(
      enterprise_management::CloudPolicySettings* policy);
};
extern const std::array<StringListPolicyAccess, 0> kStringListPolicyAccess;

}  // namespace policy

#endif  // __BINDINGS_POLICY_CONSTANTS_H_
'''

EXPECTED_CROS_POLICY_CONSTANTS_SOURCE = '''
#include "bindings/cloud_policy.pb.h"
#include "bindings/policy_constants.h"

namespace em = enterprise_management;

namespace policy {

namespace key {

const char kExampleStringPolicy[] = "ExampleStringPolicy";
const char kExampleBoolPolicy[] = "ExampleBoolPolicy";
const char kExampleBoolMergeMetapolicy[] = "ExampleBoolMergeMetapolicy";
const char kExampleBoolPrecedenceMetapolicy[] = "ExampleBoolPrecedenceMetapolicy";
const char kCloudOnlyPolicy[] = "CloudOnlyPolicy";
const char kCloudManagementEnrollmentToken[] = "CloudManagementEnrollmentToken";
const char kChunkZeroLastFieldBooleanPolicy[] = "ChunkZeroLastFieldBooleanPolicy";
const char kChunkOneFirstFieldBooleanPolicy[] = "ChunkOneFirstFieldBooleanPolicy";
const char kChunkOneLastFieldBooleanPolicy[] = "ChunkOneLastFieldBooleanPolicy";
const char kChunkTwoFirstFieldStringPolicy[] = "ChunkTwoFirstFieldStringPolicy";
const char kChunkTwoLastFieldStringPolicy[] = "ChunkTwoLastFieldStringPolicy";

}  // namespace key

const char* kDevicePolicyKeys[] = {

  nullptr};

const std::array<BooleanPolicyAccess, 7> kBooleanPolicyAccess {{
  {key::kExampleBoolPolicy,
   false,
   [](em::CloudPolicySettings* policy)
       -> em::BooleanPolicyProto* {
     return policy->mutable_exampleboolpolicy();
   }
  },
  {key::kExampleBoolMergeMetapolicy,
   false,
   [](em::CloudPolicySettings* policy)
       -> em::BooleanPolicyProto* {
     return policy->mutable_exampleboolmergemetapolicy();
   }
  },
  {key::kExampleBoolPrecedenceMetapolicy,
   false,
   [](em::CloudPolicySettings* policy)
       -> em::BooleanPolicyProto* {
     return policy->mutable_exampleboolprecedencemetapolicy();
   }
  },
  {key::kCloudOnlyPolicy,
   false,
   [](em::CloudPolicySettings* policy)
       -> em::BooleanPolicyProto* {
     return policy->mutable_cloudonlypolicy();
   }
  },
  {key::kChunkZeroLastFieldBooleanPolicy,
   false,
   [](em::CloudPolicySettings* policy)
       -> em::BooleanPolicyProto* {
     return policy->mutable_chunkzerolastfieldbooleanpolicy();
   }
  },
  {key::kChunkOneFirstFieldBooleanPolicy,
   false,
   [](em::CloudPolicySettings* policy)
       -> em::BooleanPolicyProto* {
     return policy->mutable_subproto1()->mutable_chunkonefirstfieldbooleanpolicy();
   }
  },
  {key::kChunkOneLastFieldBooleanPolicy,
   false,
   [](em::CloudPolicySettings* policy)
       -> em::BooleanPolicyProto* {
     return policy->mutable_subproto1()->mutable_chunkonelastfieldbooleanpolicy();
   }
  },
}};

const std::array<IntegerPolicyAccess, 0> kIntegerPolicyAccess {{
}};

const std::array<StringPolicyAccess, 4> kStringPolicyAccess {{
  {key::kExampleStringPolicy,
   false,
   [](em::CloudPolicySettings* policy)
       -> em::StringPolicyProto* {
     return policy->mutable_examplestringpolicy();
   }
  },
  {key::kCloudManagementEnrollmentToken,
   false,
   [](em::CloudPolicySettings* policy)
       -> em::StringPolicyProto* {
     return policy->mutable_cloudmanagementenrollmenttoken();
   }
  },
  {key::kChunkTwoFirstFieldStringPolicy,
   false,
   [](em::CloudPolicySettings* policy)
       -> em::StringPolicyProto* {
     return policy->mutable_subproto2()->mutable_chunktwofirstfieldstringpolicy();
   }
  },
  {key::kChunkTwoLastFieldStringPolicy,
   false,
   [](em::CloudPolicySettings* policy)
       -> em::StringPolicyProto* {
     return policy->mutable_subproto2()->mutable_chunktwolastfieldstringpolicy();
   }
  },
}};

const std::array<StringListPolicyAccess, 0> kStringListPolicyAccess {{
}};

}  // namespace policy
'''

EXPECTED_APP_RESTRICTIONS_XML = '''
<restrictions xmlns:android="http://schemas.android.com/apk/res/android">

    <restriction
        android:key="CloudManagementEnrollmentToken"
        android:title="@string/CloudManagementEnrollmentTokenTitle"
        android:description="@string/CloudManagementEnrollmentTokenDesc"
        android:restrictionType="string"/>

    <restriction
        android:key="ChunkOneFirstFieldBooleanPolicy"
        android:title="@string/ChunkOneFirstFieldBooleanPolicyTitle"
        android:description="@string/ChunkOneFirstFieldBooleanPolicyDesc"
        android:restrictionType="bool"/>

    <restriction
        android:key="ChunkOneLastFieldBooleanPolicy"
        android:title="@string/ChunkOneLastFieldBooleanPolicyTitle"
        android:description="@string/ChunkOneLastFieldBooleanPolicyDesc"
        android:restrictionType="bool"/>

    <restriction
        android:key="ChunkTwoFirstFieldStringPolicy"
        android:title="@string/ChunkTwoFirstFieldStringPolicyTitle"
        android:description="@string/ChunkTwoFirstFieldStringPolicyDesc"
        android:restrictionType="string"/>

    <restriction
        android:key="ChunkTwoLastFieldStringPolicy"
        android:title="@string/ChunkTwoLastFieldStringPolicyTitle"
        android:description="@string/ChunkTwoLastFieldStringPolicyDesc"
        android:restrictionType="string"/>

    <restriction
        android:key="ChunkZeroLastFieldBooleanPolicy"
        android:title="@string/ChunkZeroLastFieldBooleanPolicyTitle"
        android:description="@string/ChunkZeroLastFieldBooleanPolicyDesc"
        android:restrictionType="bool"/>

    <restriction
        android:key="ExampleBoolMergeMetapolicy"
        android:title="@string/ExampleBoolMergeMetapolicyTitle"
        android:description="@string/ExampleBoolMergeMetapolicyDesc"
        android:restrictionType="bool"/>

    <restriction
        android:key="ExampleBoolPolicy"
        android:title="@string/ExampleBoolPolicyTitle"
        android:description="@string/ExampleBoolPolicyDesc"
        android:restrictionType="bool"/>

    <restriction
        android:key="ExampleBoolPrecedenceMetapolicy"
        android:title="@string/ExampleBoolPrecedenceMetapolicyTitle"
        android:description="@string/ExampleBoolPrecedenceMetapolicyDesc"
        android:restrictionType="bool"/>

    <restriction
        android:key="ExampleConflictingPolicy"
        android:title="@string/ExampleConflictingPolicyTitle"
        android:description="@string/ExampleConflictingPolicyDesc"
        android:restrictionType="bool"/>

    <restriction
        android:key="ExampleDictPolicy"
        android:title="@string/ExampleDictPolicyTitle"
        android:description="@string/ExampleDictPolicyDesc"
        android:restrictionType="string"/>

    <restriction
        android:key="ExampleIntPolicy"
        android:title="@string/ExampleIntPolicyTitle"
        android:description="@string/ExampleIntPolicyDesc"
        android:restrictionType="integer"/>

    <restriction
        android:key="ExampleListPolicy"
        android:title="@string/ExampleListPolicyTitle"
        android:description="@string/ExampleListPolicyDesc"
        android:restrictionType="string"/>

    <restriction
        android:key="ExampleStringPolicy"
        android:title="@string/ExampleStringPolicyTitle"
        android:description="@string/ExampleStringPolicyDesc"
        android:restrictionType="string"/>

    <restriction
        android:key="SensitivePolicyForMultiplePlatforms"
        android:title="@string/SensitivePolicyForMultiplePlatformsTitle"
        android:description="@string/SensitivePolicyForMultiplePlatformsDesc"
        android:restrictionType="bool"/>

</restrictions>
'''
