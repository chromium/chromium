// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/connectors/core/connectors_manager_base.h"

#include "base/feature_list.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ref.h"
#include "base/test/scoped_feature_list.h"
#include "components/enterprise/connectors/core/analysis_settings.h"
#include "components/enterprise/connectors/core/connectors_prefs.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_connectors {

namespace {

constexpr char kNormalReportingSettingsPref[] = R"([
  {
    "service_provider": "google"
  }
])";

constexpr char kNormalFileDownloadedSettingsPref[] = R"([
  {
    "service_provider": "google",
    "enable": [
      {"url_list": ["*"], "tags": ["dlp"]}
    ],
    "block_until_verdict": 1
  }
])";

#if !BUILDFLAG(IS_IOS)
constexpr char kNormalNetworkRequestSettingsPref[] = R"([
  {
    "audit": {
      "tab_domain": ["foo.com"],
      "request_domain": ["bar.org"]
    },
    "tags": ["dlp"]
  }
])";

constexpr char kMultipleNetworkRequestSettingsPref[] = R"([
  {
    "audit": {
      "tab_domain": ["foo.com"],
      "request_domain": ["bar.org"]
    },
    "tags": ["dlp"]
  },
  {
    "audit": {
      "tab_domain": ["foo.com"],
      "request_domain": ["bar.org"]
    },
    "tags": ["malware"]
  }
])";

constexpr char kPartialMatchingNetworkRequestSettingsPref[] = R"([
  {
    "audit": {
      "tab_domain": ["foo.com"],
      "request_domain": ["bar.org"]
    },
    "tags": ["dlp"]
  },
  {
    "audit": {
      "tab_domain": ["other.com"],
      "request_domain": ["bar.org"]
    },
    "tags": ["malware"]
  }
])";

constexpr char kNonAuditNetworkRequestSettingsPref[] = R"([
  {
    "block": {
      "tab_domain": ["foo.com"],
      "request_domain": ["bar.org"]
    },
    "tags": ["dlp"]
  }
])";
#endif  // !BUILDFLAG(IS_IOS)

}  // namespace

class TestConnectorsManagerBase : public ConnectorsManagerBase {
 public:
  using ConnectorsManagerBase::ConnectorsManagerBase;

  DataRegion GetDataRegion(AnalysisConnector connector) const override {
    return DataRegion::NO_PREFERENCE;
  }
};

class ConnectorsManagerBaseTest : public testing::Test {
 public:
  ConnectorsManagerBaseTest() { RegisterProfilePrefs(prefs_.registry()); }

  PrefService* pref_service() { return &prefs_; }

  class ScopedConnectorPref {
   public:
    ScopedConnectorPref(PrefService* pref_service,
                        const char* pref,
                        const char* pref_value)
        : pref_service_(pref_service), pref_(pref) {
      auto maybe_pref_value =
          base::JSONReader::Read(pref_value, base::JSON_ALLOW_TRAILING_COMMAS);
      EXPECT_TRUE(maybe_pref_value.has_value());
      if (maybe_pref_value.has_value()) {
        pref_service_->Set(pref, maybe_pref_value.value());
      }
    }

    void UpdateScopedConnectorPref(const char* pref_value) {
      auto maybe_pref_value =
          base::JSONReader::Read(pref_value, base::JSON_ALLOW_TRAILING_COMMAS);
      EXPECT_TRUE(maybe_pref_value.has_value());
      ASSERT_NE(pref_service_, nullptr);
      ASSERT_NE(pref_, nullptr);
      pref_service_->Set(pref_, maybe_pref_value.value());
    }

    ~ScopedConnectorPref() { pref_service_->ClearPref(pref_); }

   private:
    raw_ptr<PrefService> pref_service_;
    const char* pref_;
  };

 private:
  TestingPrefServiceSimple prefs_;
};

TEST_F(ConnectorsManagerBaseTest, AnalysisConnectorDisabledReturnsDefaults) {
  TestConnectorsManagerBase manager(pref_service(), GetServiceProviderConfig());

  EXPECT_FALSE(manager.DelayUntilVerdict(AnalysisConnector::FILE_DOWNLOADED));
  EXPECT_EQ(std::nullopt, manager.GetCustomMessage(
                              AnalysisConnector::FILE_DOWNLOADED, "dlp"));
  EXPECT_EQ(std::nullopt,
            manager.GetLearnMoreUrl(AnalysisConnector::FILE_DOWNLOADED, "dlp"));
  EXPECT_FALSE(manager.GetBypassJustificationRequired(
      AnalysisConnector::FILE_DOWNLOADED, "dlp"));
  EXPECT_TRUE(
      manager
          .GetAnalysisServiceProviderNames(AnalysisConnector::FILE_DOWNLOADED)
          .empty());
  EXPECT_TRUE(
      manager.GetAnalysisServiceConfigs(AnalysisConnector::FILE_DOWNLOADED)
          .empty());
  EXPECT_FALSE(manager
                   .GetAnalysisSettings(GURL("https://foo.com"),
                                        AnalysisConnector::FILE_DOWNLOADED)
                   .has_value());
}

TEST_F(ConnectorsManagerBaseTest, AnalysisConnectorEnabled) {
  TestConnectorsManagerBase manager(pref_service(), GetServiceProviderConfig());

  ScopedConnectorPref scoped_pref(pref_service(), kOnFileDownloadedPref,
                                  kNormalFileDownloadedSettingsPref);

  EXPECT_TRUE(manager.DelayUntilVerdict(AnalysisConnector::FILE_DOWNLOADED));
  EXPECT_EQ(std::vector<std::string>{"google"},
            manager.GetAnalysisServiceProviderNames(
                AnalysisConnector::FILE_DOWNLOADED));
  EXPECT_FALSE(
      manager.GetAnalysisServiceConfigs(AnalysisConnector::FILE_DOWNLOADED)
          .empty());
  EXPECT_TRUE(manager
                  .GetAnalysisSettings(GURL("https://foo.com"),
                                       AnalysisConnector::FILE_DOWNLOADED)
                  .has_value());
}

class ConnectorsManagerBaseReportingTest : public ConnectorsManagerBaseTest {
 public:
  const char* pref() const { return kOnSecurityEventPref; }
};

TEST_F(ConnectorsManagerBaseReportingTest, DynamicPolicies) {
  TestConnectorsManagerBase manager(pref_service(), GetServiceProviderConfig());
  // The cache is initially empty.
  ASSERT_TRUE(manager.GetReportingConnectorsSettingsForTesting().empty());

  {
    ScopedConnectorPref scoped_pref(pref_service(), pref(),
                                    kNormalReportingSettingsPref);

    const auto& cached_settings =
        manager.GetReportingConnectorsSettingsForTesting();
    ASSERT_FALSE(cached_settings.empty());
    ASSERT_EQ(1u, cached_settings.size());

    auto settings = cached_settings.at(0).GetReportingSettings();
    ASSERT_TRUE(settings.has_value());
  }

  // The cache should be empty again after the pref is reset.
  ASSERT_TRUE(manager.GetReportingConnectorsSettingsForTesting().empty());
}

#if !BUILDFLAG(IS_IOS)
class ConnectorsManagerBaseNetworkRequestFeatureDisabledTest
    : public ConnectorsManagerBaseTest {
 public:
  ConnectorsManagerBaseNetworkRequestFeatureDisabledTest() {
    scoped_feature_list_.InitAndDisableFeature(
        kEnableAuditOnlyNetworkRequestConnector);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(ConnectorsManagerBaseNetworkRequestFeatureDisabledTest,
       GetNetworkRequestAnalysisSettings) {
  TestConnectorsManagerBase manager(pref_service(), GetServiceProviderConfig());
  ScopedConnectorPref scoped_pref(pref_service(), kOnNetworkRequestPref,
                                  kNormalNetworkRequestSettingsPref);

  auto settings = manager.GetNetworkRequestAnalysisSettings(
      GURL("https://foo.com"), GURL("https://bar.org"));
  EXPECT_FALSE(settings.has_value());
  EXPECT_FALSE(
      manager.CanTabTriggerNetworkRequestAnalysis(GURL("https://foo.com")));
  EXPECT_FALSE(
      manager.IsAnalysisConnectorEnabled(AnalysisConnector::NETWORK_REQUEST));
  EXPECT_TRUE(
      manager
          .GetAnalysisServiceProviderNames(AnalysisConnector::NETWORK_REQUEST)
          .empty());
}

class ConnectorsManagerBaseNetworkRequestTest
    : public ConnectorsManagerBaseTest {
 public:
  ConnectorsManagerBaseNetworkRequestTest() {
    scoped_feature_list_.InitAndEnableFeature(
        kEnableAuditOnlyNetworkRequestConnector);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(ConnectorsManagerBaseNetworkRequestTest, DynamicPolicies) {
  TestConnectorsManagerBase manager(pref_service(), GetServiceProviderConfig());
  ASSERT_TRUE(manager.GetAnalysisConnectorsSettingsForTesting().empty());

  {
    ScopedConnectorPref scoped_pref(pref_service(), kOnNetworkRequestPref,
                                    kNormalNetworkRequestSettingsPref);

    const auto& cached_settings =
        manager.GetAnalysisConnectorsSettingsForTesting();
    ASSERT_EQ(1u, cached_settings.count(AnalysisConnector::NETWORK_REQUEST));
    EXPECT_TRUE(
        manager.IsAnalysisConnectorEnabled(AnalysisConnector::NETWORK_REQUEST));
    EXPECT_EQ(std::vector<std::string>{"google"},
              manager.GetAnalysisServiceProviderNames(
                  AnalysisConnector::NETWORK_REQUEST));

    auto settings = manager.GetNetworkRequestAnalysisSettings(
        GURL("https://foo.com"), GURL("https://bar.org"));
    ASSERT_TRUE(settings.has_value());
    EXPECT_EQ(1u, settings->tags.size());
    EXPECT_EQ(1u, settings->tags.count("dlp"));
    EXPECT_EQ(BlockUntilVerdict::kNoBlock, settings->block_until_verdict);
  }

  ASSERT_TRUE(manager.GetAnalysisConnectorsSettingsForTesting().empty());
  EXPECT_FALSE(
      manager.IsAnalysisConnectorEnabled(AnalysisConnector::NETWORK_REQUEST));
  EXPECT_TRUE(
      manager
          .GetAnalysisServiceProviderNames(AnalysisConnector::NETWORK_REQUEST)
          .empty());
}

TEST_F(ConnectorsManagerBaseNetworkRequestTest, NoMatchingRule) {
  TestConnectorsManagerBase manager(pref_service(), GetServiceProviderConfig());
  ScopedConnectorPref scoped_pref(pref_service(), kOnNetworkRequestPref,
                                  kNormalNetworkRequestSettingsPref);

  // Tab URL mismatch.
  auto settings = manager.GetNetworkRequestAnalysisSettings(
      GURL("https://nonmatching.com"), GURL("https://bar.org"));
  EXPECT_FALSE(settings.has_value());

  // Request URL mismatch.
  settings = manager.GetNetworkRequestAnalysisSettings(
      GURL("https://foo.com"), GURL("https://nonmatching.org"));
  EXPECT_FALSE(settings.has_value());
}

TEST_F(ConnectorsManagerBaseNetworkRequestTest, MultipleMatchingRules) {
  TestConnectorsManagerBase manager(pref_service(), GetServiceProviderConfig());
  ScopedConnectorPref scoped_pref(pref_service(), kOnNetworkRequestPref,
                                  kMultipleNetworkRequestSettingsPref);

  auto settings = manager.GetNetworkRequestAnalysisSettings(
      GURL("https://foo.com"), GURL("https://bar.org"));
  ASSERT_TRUE(settings.has_value());
  EXPECT_EQ(2u, settings->tags.size());
  EXPECT_EQ(1u, settings->tags.count("dlp"));
  EXPECT_EQ(1u, settings->tags.count("malware"));
  EXPECT_EQ(BlockUntilVerdict::kNoBlock, settings->block_until_verdict);
}

TEST_F(ConnectorsManagerBaseNetworkRequestTest, PartialMatchingRules) {
  TestConnectorsManagerBase manager(pref_service(), GetServiceProviderConfig());
  ScopedConnectorPref scoped_pref(pref_service(), kOnNetworkRequestPref,
                                  kPartialMatchingNetworkRequestSettingsPref);

  auto settings = manager.GetNetworkRequestAnalysisSettings(
      GURL("https://foo.com"), GURL("https://bar.org"));
  ASSERT_TRUE(settings.has_value());
  EXPECT_EQ(1u, settings->tags.size());
  EXPECT_EQ(1u, settings->tags.count("dlp"));
  EXPECT_EQ(0u, settings->tags.count("malware"));

  settings = manager.GetNetworkRequestAnalysisSettings(
      GURL("https://other.com"), GURL("https://bar.org"));
  ASSERT_TRUE(settings.has_value());
  EXPECT_EQ(1u, settings->tags.size());
  EXPECT_EQ(0u, settings->tags.count("dlp"));
  EXPECT_EQ(1u, settings->tags.count("malware"));
}

TEST_F(ConnectorsManagerBaseNetworkRequestTest, NonAuditRule) {
  TestConnectorsManagerBase manager(pref_service(), GetServiceProviderConfig());
  ScopedConnectorPref scoped_pref(pref_service(), kOnNetworkRequestPref,
                                  kNonAuditNetworkRequestSettingsPref);

  auto settings = manager.GetNetworkRequestAnalysisSettings(
      GURL("https://foo.com"), GURL("https://bar.org"));
  EXPECT_FALSE(settings.has_value());
  EXPECT_FALSE(
      manager.CanTabTriggerNetworkRequestAnalysis(GURL("https://foo.com")));
}

TEST_F(ConnectorsManagerBaseNetworkRequestTest, EmptyPolicy) {
  TestConnectorsManagerBase manager(pref_service(), GetServiceProviderConfig());
  ASSERT_TRUE(manager.GetAnalysisConnectorsSettingsForTesting().empty());

  ScopedConnectorPref scoped_pref(pref_service(), kOnNetworkRequestPref, "[]");
  auto settings = manager.GetNetworkRequestAnalysisSettings(
      GURL("https://foo.com"), GURL("https://bar.org"));
  EXPECT_FALSE(settings.has_value());
  EXPECT_FALSE(
      manager.CanTabTriggerNetworkRequestAnalysis(GURL("https://foo.com")));
  EXPECT_FALSE(
      manager.IsAnalysisConnectorEnabled(AnalysisConnector::NETWORK_REQUEST));
  EXPECT_TRUE(
      manager
          .GetAnalysisServiceProviderNames(AnalysisConnector::NETWORK_REQUEST)
          .empty());
}

TEST_F(ConnectorsManagerBaseNetworkRequestTest,
       CanTabTriggerNetworkRequestAnalysis) {
  TestConnectorsManagerBase manager(pref_service(), GetServiceProviderConfig());
  EXPECT_FALSE(
      manager.CanTabTriggerNetworkRequestAnalysis(GURL("https://foo.com")));

  {
    ScopedConnectorPref scoped_pref(pref_service(), kOnNetworkRequestPref,
                                    kNormalNetworkRequestSettingsPref);
    EXPECT_TRUE(
        manager.CanTabTriggerNetworkRequestAnalysis(GURL("https://foo.com")));
    EXPECT_FALSE(manager.CanTabTriggerNetworkRequestAnalysis(
        GURL("https://nonmatching.com")));
  }

  EXPECT_FALSE(
      manager.CanTabTriggerNetworkRequestAnalysis(GURL("https://foo.com")));

  {
    ScopedConnectorPref scoped_pref(pref_service(), kOnNetworkRequestPref,
                                    kPartialMatchingNetworkRequestSettingsPref);
    EXPECT_TRUE(
        manager.CanTabTriggerNetworkRequestAnalysis(GURL("https://foo.com")));
    EXPECT_TRUE(
        manager.CanTabTriggerNetworkRequestAnalysis(GURL("https://other.com")));
  }

  EXPECT_FALSE(
      manager.CanTabTriggerNetworkRequestAnalysis(GURL("https://foo.com")));
  EXPECT_FALSE(
      manager.CanTabTriggerNetworkRequestAnalysis(GURL("https://other.com")));
}
#endif  // !BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_ANDROID)
// On Android, the paste and file upload connectors roll out behind feature
// flags. While the flag is off, a set policy must not produce any settings.
struct AndroidFlagGatedConnector {
  AnalysisConnector connector;
  const char* pref;
  raw_ref<const base::Feature> feature;
};

class ConnectorsManagerBaseAndroidFlagTest
    : public ConnectorsManagerBaseTest,
      public testing::WithParamInterface<AndroidFlagGatedConnector> {
 protected:
  AnalysisConnector connector() const { return GetParam().connector; }
  const char* pref() const { return GetParam().pref; }
  const base::Feature& feature() const { return *GetParam().feature; }
};

TEST_P(ConnectorsManagerBaseAndroidFlagTest, DisabledWithoutFeature) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(feature());
  TestConnectorsManagerBase manager(pref_service(), GetServiceProviderConfig());
  ScopedConnectorPref scoped_pref(pref_service(), pref(),
                                  kNormalFileDownloadedSettingsPref);

  EXPECT_FALSE(manager.IsAnalysisConnectorEnabled(connector()));
  EXPECT_FALSE(manager.GetAnalysisSettings(GURL("https://foo.com"), connector())
                   .has_value());
  EXPECT_TRUE(manager.GetAnalysisServiceProviderNames(connector()).empty());
  EXPECT_TRUE(manager.GetAnalysisConnectorsSettingsForTesting().empty());
}

TEST_P(ConnectorsManagerBaseAndroidFlagTest, EnabledWithFeature) {
  base::test::ScopedFeatureList scoped_feature_list(feature());
  TestConnectorsManagerBase manager(pref_service(), GetServiceProviderConfig());
  ASSERT_TRUE(manager.GetAnalysisConnectorsSettingsForTesting().empty());

  {
    ScopedConnectorPref scoped_pref(pref_service(), pref(),
                                    kNormalFileDownloadedSettingsPref);

    EXPECT_TRUE(manager.IsAnalysisConnectorEnabled(connector()));
    EXPECT_TRUE(
        manager.GetAnalysisSettings(GURL("https://foo.com"), connector())
            .has_value());
    EXPECT_EQ(std::vector<std::string>{"google"},
              manager.GetAnalysisServiceProviderNames(connector()));
  }

  // Pref observation clears the cache when the pref is cleared.
  EXPECT_FALSE(manager.IsAnalysisConnectorEnabled(connector()));
  EXPECT_TRUE(manager.GetAnalysisConnectorsSettingsForTesting().empty());
}

INSTANTIATE_TEST_SUITE_P(
    ,
    ConnectorsManagerBaseAndroidFlagTest,
    testing::Values(
        AndroidFlagGatedConnector{AnalysisConnector::BULK_DATA_ENTRY,
                                  kOnBulkDataEntryPref,
                                  raw_ref(kEnableBulkDataEntryAndroid)},
        AndroidFlagGatedConnector{
            AnalysisConnector::FILE_ATTACHED, kOnFileAttachedPref,
            raw_ref(kEnableFileAttachedEnterpriseScanOnClank)}),
    [](const testing::TestParamInfo<AndroidFlagGatedConnector>& info) {
      return info.param.connector == AnalysisConnector::BULK_DATA_ENTRY
                 ? "BulkDataEntry"
                 : "FileAttached";
    });
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace enterprise_connectors
