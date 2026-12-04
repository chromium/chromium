// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/certificate_manager/client_cert_sources.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/test/gmock_callback_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/enterprise/browser/controller/chrome_browser_cloud_management_controller.h"
#include "components/enterprise/client_certificates/core/client_identity.h"
#include "components/enterprise/client_certificates/core/features.h"
#include "components/enterprise/client_certificates/core/mock_certificate_provisioning_service.h"
#include "components/enterprise/client_certificates/core/mock_private_key.h"
#include "net/cert/x509_certificate.h"
#include "net/ssl/test_ssl_private_key.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "testing/gmock/include/gmock/gmock.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

TEST(ClientCertSourcesUnitTest, ClientCertStoreLoaderSimultaneousCalls) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  mojo::Remote<certificate_manager::mojom::CertificateManagerPage>
      fake_page_remote;

  std::unique_ptr<CertificateManagerPageHandler::CertSource> cert_source =
      CreatePlatformClientCertSource(&fake_page_remote, &profile);
  base::test::TestFuture<
      std::vector<certificate_manager::mojom::SummaryCertInfoPtr>>
      get_certs_waiter1;
  base::test::TestFuture<
      std::vector<certificate_manager::mojom::SummaryCertInfoPtr>>
      get_certs_waiter2;
  cert_source->GetCertificateInfos(get_certs_waiter1.GetCallback());
  cert_source->GetCertificateInfos(get_certs_waiter2.GetCallback());
  EXPECT_TRUE(get_certs_waiter1.Wait());
  EXPECT_TRUE(get_certs_waiter2.Wait());
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Verifies that `CreateProvisionedClientCertSource()` returns an empty list
// without crashing when neither profile nor browser provisioning services are
// available (resulting in a null loader).
TEST(ClientCertSourcesUnitTest, ProvisionedClientCertSourceNullLoader) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  Profile* otr_profile =
      profile.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(otr_profile);

  std::unique_ptr<CertificateManagerPageHandler::CertSource> cert_source =
      CreateProvisionedClientCertSource(otr_profile);
  ASSERT_TRUE(cert_source);

  base::test::TestFuture<
      std::vector<certificate_manager::mojom::SummaryCertInfoPtr>>
      first_waiter;
  cert_source->GetCertificateInfos(first_waiter.GetCallback());
  EXPECT_TRUE(first_waiter.Take().empty());

  // Exercise the cached `certs_` branch as well.
  base::test::TestFuture<
      std::vector<certificate_manager::mojom::SummaryCertInfoPtr>>
      second_waiter;
  cert_source->GetCertificateInfos(second_waiter.GetCallback());
  EXPECT_TRUE(second_waiter.Take().empty());
}

// Verifies that `CreateProvisionedClientCertSource()` returns browser-level
// certificates for regular profiles, omits them for off-the-record profiles by
// default, and returns them for off-the-record profiles when
// `kDisableBrowserClientCertificatesInIncognito` is disabled.
TEST(ClientCertSourcesUnitTest,
     ProvisionedClientCertSourceRegularVsOffTheRecord) {
  using ::base::test::RunOnceCallback;
  using ::testing::_;
  using ::testing::StrictMock;

  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;

  scoped_refptr<net::X509Certificate> test_cert =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "client_1.pem");
  ASSERT_TRUE(test_cert);
  auto mock_private_key =
      base::MakeRefCounted<StrictMock<client_certificates::MockPrivateKey>>(
          client_certificates::PrivateKeySource::kUnexportableKey,
          net::CreateFailSigningSSLPrivateKey());
  client_certificates::ClientIdentity test_identity(
      "browser_cert", std::move(mock_private_key), std::move(test_cert));

  const std::string expected_sha256_hex =
      base::HexEncodeLower(net::X509Certificate::CalculateFingerprint256(
          test_identity.certificate->cert_buffer()));

  auto browser_service = std::make_unique<
      StrictMock<client_certificates::MockCertificateProvisioningService>>();
  EXPECT_CALL(*browser_service, GetManagedIdentity(_))
      .WillOnce(RunOnceCallback<0>(test_identity))
      .WillOnce(RunOnceCallback<0>(test_identity));

  policy::ChromeBrowserCloudManagementController* controller =
      TestingBrowserProcess::GetGlobal()
          ->browser_policy_connector()
          ->chrome_browser_cloud_management_controller();
  controller->SetCertificateProvisioningServiceForTesting(
      std::move(browser_service));
  base::ScopedClosureRunner reset_provisioning_service(
      base::BindOnce(&policy::ChromeBrowserCloudManagementController::
                         SetCertificateProvisioningServiceForTesting,
                     base::Unretained(controller), nullptr));

  std::unique_ptr<CertificateManagerPageHandler::CertSource> regular_source =
      CreateProvisionedClientCertSource(&profile);
  base::test::TestFuture<
      std::vector<certificate_manager::mojom::SummaryCertInfoPtr>>
      regular_waiter;
  regular_source->GetCertificateInfos(regular_waiter.GetCallback());
  std::vector<certificate_manager::mojom::SummaryCertInfoPtr> regular_infos =
      regular_waiter.Take();
  ASSERT_EQ(1u, regular_infos.size());
  EXPECT_EQ(expected_sha256_hex, regular_infos[0]->sha256hash_hex);
  EXPECT_FALSE(regular_infos[0]->is_deletable);

  Profile* otr_profile =
      profile.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(otr_profile);
  std::unique_ptr<CertificateManagerPageHandler::CertSource> otr_source =
      CreateProvisionedClientCertSource(otr_profile);
  base::test::TestFuture<
      std::vector<certificate_manager::mojom::SummaryCertInfoPtr>>
      otr_waiter;
  otr_source->GetCertificateInfos(otr_waiter.GetCallback());
  EXPECT_TRUE(otr_waiter.Take().empty());

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      client_certificates::features::
          kDisableBrowserClientCertificatesInIncognito);
  std::unique_ptr<CertificateManagerPageHandler::CertSource>
      flag_disabled_otr_source = CreateProvisionedClientCertSource(otr_profile);
  base::test::TestFuture<
      std::vector<certificate_manager::mojom::SummaryCertInfoPtr>>
      flag_disabled_waiter;
  flag_disabled_otr_source->GetCertificateInfos(
      flag_disabled_waiter.GetCallback());
  std::vector<certificate_manager::mojom::SummaryCertInfoPtr>
      flag_disabled_infos = flag_disabled_waiter.Take();
  ASSERT_EQ(1u, flag_disabled_infos.size());
  EXPECT_EQ(expected_sha256_hex, flag_disabled_infos[0]->sha256hash_hex);
  EXPECT_FALSE(flag_disabled_infos[0]->is_deletable);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
