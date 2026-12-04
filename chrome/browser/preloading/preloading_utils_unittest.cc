// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/preloading/preloading_utils.h"

#include <optional>
#include <string>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/universal_optout/features.h"
#include "components/universal_optout/prefs.h"
#include "content/public/common/content_features.h"
#include "net/http/http_request_headers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/global_privacy_control/global_privacy_control_util.h"
#include "third_party/blink/public/common/loader/loader_constants.h"

namespace preloading_utils {
namespace {

class PreloadingUtilsPrivacyHeadersTest : public testing::Test {
 public:
  PreloadingUtilsPrivacyHeadersTest() {
    prefs_.registry()->RegisterBooleanPref(prefs::kEnableDoNotTrack, false);
    prefs_.registry()->RegisterBooleanPref(
        universal_optout::prefs::kUniversalOptOutEnabled, false);
  }

 protected:
  TestingPrefServiceSimple prefs_;
};

TEST_F(PreloadingUtilsPrivacyHeadersTest, OmittedByDefault) {
  net::HttpRequestHeaders headers;
  AddPrefetchPrivacyHeaders(&prefs_, headers);

  EXPECT_FALSE(headers.HasHeader(blink::kDoNotTrackHeader));
  EXPECT_FALSE(headers.HasHeader(blink::kGlobalPrivacyControlHeader));
}

TEST_F(PreloadingUtilsPrivacyHeadersTest, SendsDntWhenPrefEnabled) {
  prefs_.SetBoolean(prefs::kEnableDoNotTrack, true);

  net::HttpRequestHeaders headers;
  AddPrefetchPrivacyHeaders(&prefs_, headers);

  EXPECT_EQ(headers.GetHeader(blink::kDoNotTrackHeader),
            std::optional<std::string>("1"));
  EXPECT_FALSE(headers.HasHeader(blink::kGlobalPrivacyControlHeader));
}

TEST_F(PreloadingUtilsPrivacyHeadersTest, GpcOmittedWhenFeaturesDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/
      {universal_optout::features::kUniversalOptOutSettings,
       blink::features::kGlobalPrivacyControlApi,
       blink::features::kGlobalPrivacyControlForce});
  prefs_.SetBoolean(universal_optout::prefs::kUniversalOptOutEnabled, true);

  net::HttpRequestHeaders headers;
  AddPrefetchPrivacyHeaders(&prefs_, headers);

  EXPECT_FALSE(headers.HasHeader(blink::kGlobalPrivacyControlHeader));
}

TEST_F(PreloadingUtilsPrivacyHeadersTest,
       GpcOmittedWhenOnlyUniversalOptOutSettingsEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {universal_optout::features::kUniversalOptOut,
       universal_optout::features::kUniversalOptOutSettings},
      /*disabled_features=*/
      {blink::features::kGlobalPrivacyControlApi,
       blink::features::kGlobalPrivacyControlForce});
  prefs_.SetBoolean(universal_optout::prefs::kUniversalOptOutEnabled, true);

  net::HttpRequestHeaders headers;
  AddPrefetchPrivacyHeaders(&prefs_, headers);

  EXPECT_FALSE(headers.HasHeader(blink::kGlobalPrivacyControlHeader));
}

TEST_F(PreloadingUtilsPrivacyHeadersTest,
       GpcOmittedWhenOnlyGlobalPrivacyControlApiEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{blink::features::kGlobalPrivacyControlApi},
      /*disabled_features=*/
      {universal_optout::features::kUniversalOptOutSettings,
       blink::features::kGlobalPrivacyControlForce});
  prefs_.SetBoolean(universal_optout::prefs::kUniversalOptOutEnabled, true);

  net::HttpRequestHeaders headers;
  AddPrefetchPrivacyHeaders(&prefs_, headers);

  EXPECT_FALSE(headers.HasHeader(blink::kGlobalPrivacyControlHeader));
}

TEST_F(PreloadingUtilsPrivacyHeadersTest,
       GpcOmittedWhenUniversalOptOutDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {universal_optout::features::kUniversalOptOutSettings,
       blink::features::kGlobalPrivacyControlApi},
      /*disabled_features=*/
      {universal_optout::features::kUniversalOptOut,
       blink::features::kGlobalPrivacyControlForce});
  prefs_.SetBoolean(universal_optout::prefs::kUniversalOptOutEnabled, true);

  net::HttpRequestHeaders headers;
  AddPrefetchPrivacyHeaders(&prefs_, headers);

  EXPECT_FALSE(headers.HasHeader(blink::kGlobalPrivacyControlHeader));
}

TEST_F(PreloadingUtilsPrivacyHeadersTest, SendsGpcWhenFeaturesAndPrefEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {universal_optout::features::kUniversalOptOut,
       universal_optout::features::kUniversalOptOutSettings,
       blink::features::kGlobalPrivacyControlApi,
       blink::features::kGlobalPrivacyControlAlwaysSample},
      /*disabled_features=*/{blink::features::kGlobalPrivacyControlForce});

  // Pref off: header should not be sent.
  {
    net::HttpRequestHeaders headers;
    AddPrefetchPrivacyHeaders(&prefs_, headers);
    EXPECT_FALSE(headers.HasHeader(blink::kGlobalPrivacyControlHeader));
  }

  // Pref on: header should be sent and source metric recorded.
  prefs_.SetBoolean(universal_optout::prefs::kUniversalOptOutEnabled, true);
  base::HistogramTester histogram_tester;
  net::HttpRequestHeaders headers;
  AddPrefetchPrivacyHeaders(&prefs_, headers);

  EXPECT_EQ(headers.GetHeader(blink::kGlobalPrivacyControlHeader),
            std::optional<std::string>("1"));
  histogram_tester.ExpectUniqueSample(
      "Network.GlobalPrivacyControlSource.Subsampled",
      blink::GPCSignalSourceType::kPrefetch, 1);
}

TEST_F(PreloadingUtilsPrivacyHeadersTest,
       SendsGpcWhenGlobalPrivacyControlForceEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{blink::features::kGlobalPrivacyControlForce},
      /*disabled_features=*/
      {universal_optout::features::kUniversalOptOutSettings,
       blink::features::kGlobalPrivacyControlApi});

  net::HttpRequestHeaders headers;
  AddPrefetchPrivacyHeaders(&prefs_, headers);

  EXPECT_EQ(headers.GetHeader(blink::kGlobalPrivacyControlHeader),
            std::optional<std::string>("1"));
  EXPECT_FALSE(headers.HasHeader(blink::kDoNotTrackHeader));
}

TEST_F(PreloadingUtilsPrivacyHeadersTest, KillswitchDisablesAllHeaders) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {universal_optout::features::kUniversalOptOut,
       universal_optout::features::kUniversalOptOutSettings,
       blink::features::kGlobalPrivacyControlApi,
       blink::features::kGlobalPrivacyControlForce},
      /*disabled_features=*/{features::kPrefetchPrivacyHeaders});
  prefs_.SetBoolean(prefs::kEnableDoNotTrack, true);
  prefs_.SetBoolean(universal_optout::prefs::kUniversalOptOutEnabled, true);

  net::HttpRequestHeaders headers;
  AddPrefetchPrivacyHeaders(&prefs_, headers);

  EXPECT_FALSE(headers.HasHeader(blink::kDoNotTrackHeader));
  EXPECT_FALSE(headers.HasHeader(blink::kGlobalPrivacyControlHeader));
}

TEST_F(PreloadingUtilsPrivacyHeadersTest, DoesNotOverwriteExistingHeaders) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {universal_optout::features::kUniversalOptOut,
       universal_optout::features::kUniversalOptOutSettings,
       blink::features::kGlobalPrivacyControlApi},
      /*disabled_features=*/{});
  prefs_.SetBoolean(prefs::kEnableDoNotTrack, true);
  prefs_.SetBoolean(universal_optout::prefs::kUniversalOptOutEnabled, true);

  net::HttpRequestHeaders headers;
  headers.SetHeader(blink::kDoNotTrackHeader, "0");
  headers.SetHeader(blink::kGlobalPrivacyControlHeader, "0");

  AddPrefetchPrivacyHeaders(&prefs_, headers);

  EXPECT_EQ(headers.GetHeader(blink::kDoNotTrackHeader),
            std::optional<std::string>("0"));
  EXPECT_EQ(headers.GetHeader(blink::kGlobalPrivacyControlHeader),
            std::optional<std::string>("0"));
}

TEST_F(PreloadingUtilsPrivacyHeadersTest, HandlesNullPrefs) {
  {
    net::HttpRequestHeaders headers;
    AddPrefetchPrivacyHeaders(/*prefs=*/nullptr, headers);
    EXPECT_FALSE(headers.HasHeader(blink::kDoNotTrackHeader));
    EXPECT_FALSE(headers.HasHeader(blink::kGlobalPrivacyControlHeader));
  }

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kGlobalPrivacyControlForce);
  net::HttpRequestHeaders headers;
  AddPrefetchPrivacyHeaders(/*prefs=*/nullptr, headers);

  EXPECT_FALSE(headers.HasHeader(blink::kDoNotTrackHeader));
  EXPECT_EQ(headers.GetHeader(blink::kGlobalPrivacyControlHeader),
            std::optional<std::string>("1"));
}

}  // namespace
}  // namespace preloading_utils
