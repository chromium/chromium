// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/reporting_util.h"

#include <vector>

#include "base/test/protobuf_matchers.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_testing_helper.h"
#include "chrome/test/base/testing_profile.h"
#include "components/enterprise/common/proto/synced_from_google3/chrome_reporting_entity.pb.h"
#include "components/enterprise/common/proto/upload_request_response.pb.h"
#include "components/enterprise/isolated_mode/isolated_mode_features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace reporting {

namespace {

using ProfileProto = ::chrome::cros::reporting::proto::Profile;

// The parameter is whether Milestone 2 of Enterprise Isolated Mode, which
// gates the profile type of the upload requests, is enabled.
class ReportingUtilTest : public testing::TestWithParam<bool> {
 public:
  void SetUp() override { profile_testing_helper_.SetUp(); }

 protected:
  bool IsProfileTypeReported() const { return GetParam(); }

  static std::vector<base::test::FeatureRef> Milestone2If(bool condition) {
    if (!condition) {
      return {};
    }
    return {enterprise_isolated_mode::kEnterpriseIsolatedModeMilestone2};
  }

  ProfileProto::ProfileType GetUploadedProfileType(Profile* profile) {
    return CreateUploadEventsRequest(profile).profile().profile_type();
  }

  // Set before `profile_testing_helper_` creates the task environment.
  base::test::ScopedFeatureList feature_list_{
      /*enabled_features=*/Milestone2If(IsProfileTypeReported()),
      /*disabled_features=*/Milestone2If(!IsProfileTypeReported())};
  ProfileTestingHelper profile_testing_helper_;
};

TEST_P(ReportingUtilTest, UploadEventsRequestProfileTypeIsolated) {
  Profile* isolated_profile = profile_testing_helper_.isolated_mode_profile();
  ASSERT_TRUE(isolated_profile->IsEnterpriseIsolatedModeProfile());

  EXPECT_EQ(GetUploadedProfileType(isolated_profile),
            IsProfileTypeReported() ? ProfileProto::ISOLATED
                                    : ProfileProto::PROFILE_TYPE_UNSPECIFIED);
}

// Only Isolated Mode profiles are marked: the profile type is left unset for
// regular profiles.
TEST_P(ReportingUtilTest, UploadEventsRequestProfileTypeRegular) {
  EXPECT_EQ(GetUploadedProfileType(profile_testing_helper_.regular_profile()),
            ProfileProto::PROFILE_TYPE_UNSPECIFIED);
  // The parent of an Isolated Mode profile is itself a regular profile.
  EXPECT_EQ(GetUploadedProfileType(
                profile_testing_helper_.isolated_mode_parent_profile()),
            ProfileProto::PROFILE_TYPE_UNSPECIFIED);
}

// The profile type is also left unset for the other Off-The-Record profiles.
TEST_P(ReportingUtilTest, UploadEventsRequestProfileTypeOtherOffTheRecord) {
  EXPECT_EQ(GetUploadedProfileType(profile_testing_helper_.incognito_profile()),
            ProfileProto::PROFILE_TYPE_UNSPECIFIED);
  EXPECT_EQ(GetUploadedProfileType(profile_testing_helper_.guest_profile_otr()),
            ProfileProto::PROFILE_TYPE_UNSPECIFIED);
}

// Without the profile type, the requests of an Isolated Mode profile and of
// its parent profile are the same.
TEST_P(ReportingUtilTest, UploadEventsRequestIsolatedDiffersOnlyInProfileType) {
  auto isolated_request = CreateUploadEventsRequest(
      profile_testing_helper_.isolated_mode_profile());
  auto parent_request = CreateUploadEventsRequest(
      profile_testing_helper_.isolated_mode_parent_profile());

  EXPECT_FALSE(isolated_request.profile().profile_path().empty());

  isolated_request.mutable_profile()->clear_profile_type();
  EXPECT_THAT(isolated_request, base::test::EqualsProto(parent_request));
}

TEST_P(ReportingUtilTest, UploadEventsRequestWithoutProfile) {
  auto request = CreateUploadEventsRequest(nullptr);

  EXPECT_FALSE(request.has_profile());
}

INSTANTIATE_TEST_SUITE_P(,
                         ReportingUtilTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Milestone2Enabled"
                                             : "Milestone2Disabled";
                         });

}  // namespace

}  // namespace reporting
