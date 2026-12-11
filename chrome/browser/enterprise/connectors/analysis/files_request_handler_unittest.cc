// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/analysis/files_request_handler.h"

#include <map>
#include <set>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/path_service.h"
#include "base/strings/to_string.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_info.h"
#include "chrome/browser/enterprise/connectors/common.h"
#include "chrome/browser/enterprise/connectors/connectors_service.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/enterprise/connectors/test/fake_content_analysis_delegate.h"
#include "chrome/browser/enterprise/connectors/test/fake_files_request_handler.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/browser/safe_browsing/cloud_content_scanning/deep_scanning_utils.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/common/proto/connectors.pb.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/binary_upload_service.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/file_access/test/mock_scoped_file_access_delegate.h"
#include "components/prefs/testing_pref_service.h"
#include "components/safe_browsing/core/common/features.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock-matchers.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_connectors {

namespace {

constexpr char kDmToken[] = "dm_token";
constexpr char kUserActionId[] = "123";
constexpr char kTabTitle[] = "tab_title";
constexpr char kContentTransferMethod[] = "CONTENT_TRANSFER_METHOD_FILE_PICKER";
constexpr char kTestUrl[] = "http://example.com/";
constexpr int64_t kLargeFileSize = 250 * 1024 * 1024 + 1;
base::TimeDelta kResponseDelay = base::Seconds(0);

constexpr char kBlockingScansForDlpAndMalware[] = R"(
{
  "service_provider": "google",
  "enable": [
    {
      "url_list": ["*"],
      "tags": ["dlp", "malware"]
    }
  ],
  "block_until_verdict": 1
})";

constexpr char kBlockingScansForDlp[] = R"(
{
  "service_provider": "google",
  "enable": [
    {
      "url_list": ["*"],
      "tags": ["dlp"]
    }
  ],
  "block_until_verdict": 1
})";

constexpr char kBlockingScansForMalware[] = R"(
{
  "service_provider": "google",
  "enable": [
    {
      "url_list": ["*"],
      "tags": ["dlp"]
    }
  ],
  "block_until_verdict": 1
})";

#if BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)
constexpr char kLocalServiceProvider[] = R"(
{
  "service_provider": "local_user_agent",
  "enable": [
    {
      "url_list": ["*"],
      "tags": ["dlp"]
    }
  ]
})";
#endif  // BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)

constexpr char kNothingEnabled[] = R"({ "service_provider": "google" })";

class ScopedSetDMToken {
 public:
  explicit ScopedSetDMToken(const policy::DMToken& dm_token) {
    SetDMTokenForTesting(dm_token);
  }
  ~ScopedSetDMToken() {
    SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());
  }
};

class BaseTest : public testing::Test {
 public:
  BaseTest() : profile_manager_(TestingBrowserProcess::GetGlobal()) {
    EXPECT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile("test-user");
  }

  [[nodiscard]] std::vector<base::FilePath> CreateFilesForTest(
      const std::vector<base::FilePath::StringType>& file_names,
      const std::string& content = "content") {
    std::vector<base::FilePath> paths;
    EXPECT_TRUE(temp_dir_.CreateUniqueTempDir());
    for (const auto& file_name : file_names) {
      base::FilePath path = temp_dir_.GetPath().Append(file_name);
      base::File file(path, base::File::FLAG_CREATE | base::File::FLAG_WRITE);
      file.WriteAtCurrentPos(base::as_byte_span(content));
      paths.emplace_back(path);
    }
    return paths;
  }

  Profile* profile() { return profile_; }

 protected:
  // Must outlive `task_environment_` so that ThreadPool tasks never observe
  // the FeatureList being torn down while they are still running.
  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  TestingPrefServiceSimple pref_service_;
  TestingProfileManager profile_manager_;
  raw_ptr<TestingProfile> profile_;
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<test::FakeFilesRequestHandler> fake_files_request_handler_;
};

MATCHER_P3(MatchesRequestHandlerResult, complies, final_result, tag, "") {
  bool complies_matches = arg.complies == complies;
  bool final_result_matches = arg.final_result == final_result;
  bool tag_matches = arg.tag == tag;

  return complies_matches && final_result_matches && tag_matches;
}

class TestContentAnalysisInfo : public ContentAnalysisInfo {
 public:
  explicit TestContentAnalysisInfo(
      const enterprise_connectors::AnalysisSettings& settings,
      int user_action_requests_count)
      : settings_(settings),
        user_action_requests_count_(user_action_requests_count) {}

  const AnalysisSettings& settings() const override { return settings_.get(); }

  signin::IdentityManager* identity_manager() const override { return nullptr; }

  // These methods correspond to fields in `BinaryUploadRequest`.
  int user_action_requests_count() const override {
    return user_action_requests_count_;
  }

  std::string tab_title() const override { return kTabTitle; }

  std::string user_action_id() const override { return kUserActionId; }

  std::string email() const override { return "test@user.com"; }

  const GURL& url() const override { return tab_url(); }

  const GURL& tab_url() const override {
    static GURL url(kTestUrl);
    return url;
  }

  ContentAnalysisRequest::Reason reason() const override {
    return ContentAnalysisRequest::FILE_PICKER_DIALOG;
  }

  google::protobuf::RepeatedPtrField<::safe_browsing::ReferrerChainEntry>
  referrer_chain() const override {
    return google::protobuf::RepeatedPtrField<
        ::safe_browsing::ReferrerChainEntry>();
  }

  google::protobuf::RepeatedPtrField<std::string> frame_url_chain()
      const override {
    return {};
  }

  content::WebContents* web_contents() const override { return nullptr; }

 private:
  const raw_ref<const enterprise_connectors::AnalysisSettings> settings_;
  int user_action_requests_count_ = 0;
};

}  // namespace

// Make a RequestHandlerResult show nicely in google tests.
// It's important that PrintTo() is defined in the SAME namespace that defines
// RequestHandlerResult.  C++'s look-up rules rely on that. Additionally, it
// cannot go into the anonymous namespace.
void PrintTo(const RequestHandlerResult& request_handler_result,
             std::ostream* os) {
  *os << "RequestHandlerResult: (";
  *os << "complies: " << base::ToString(request_handler_result.complies)
      << ", ";

  *os << "final_result: "
      << static_cast<int>(request_handler_result.final_result) << "(";
  switch (request_handler_result.final_result) {
    case FinalContentAnalysisResult::FAILURE:
      *os << "FAILURE";
      break;
    case FinalContentAnalysisResult::FAIL_CLOSED:
      *os << "FAIL_CLOSED";
      break;
    case FinalContentAnalysisResult::LARGE_FILES:
      *os << "LARGE_FILES";
      break;
    case FinalContentAnalysisResult::ENCRYPTED_FILES:
      *os << "ENCRYPTED_FILES";
      break;
    case FinalContentAnalysisResult::WARNING:
      *os << "WARNING";
      break;
    case FinalContentAnalysisResult::SUCCESS:
      *os << "SUCCESS";
      break;
    case FinalContentAnalysisResult::FORCE_SAVE_TO_CLOUD:
      *os << "FORCE_SAVE_TO_CLOUD";
      break;
    case FinalContentAnalysisResult::KEPT_IN_MANAGED_CHROME:
      *os << "KEPT_IN_MANAGED_CHROME";
      break;
    case FinalContentAnalysisResult::CANCELLED:
      *os << "CANCELLED";
      break;
  }
  *os << "), tag: \"" << request_handler_result.tag << "\")";
}

class FilesRequestHandlerTest : public BaseTest {
 public:
  FilesRequestHandlerTest() = default;

 protected:
  std::optional<std::vector<RequestHandlerResult>> ScanUpload(
      const std::vector<base::FilePath>& paths) {
    // The settings need to exist until the "scanning" has completed, we can
    // thus not pass it into test::FakeFilesRequestHandler as a rvalue
    // reference.
    std::optional<AnalysisSettings> settings = GetSettings();
    if (!settings.has_value()) {
      return std::nullopt;
    }

    using ResultFuture =
        base::test::TestFuture<std::vector<RequestHandlerResult>>;
    ResultFuture future;

    TestContentAnalysisInfo info(*settings, paths.size());
    // The access point is only used for metrics, so its value doesn't affect
    // the tests in this file and can always be the same.
    fake_files_request_handler_ =
        std::make_unique<test::FakeFilesRequestHandler>(
            base::BindRepeating(
                &FilesRequestHandlerTest::FakeFileUploadCallback,
                weak_ptr_factory_.GetWeakPtr(),
                settings->cloud_or_local_settings.is_cloud_analysis()),
            /*content_analysis_info=*/&info,
            /*upload_service=*/nullptr, profile_, GURL(kTestUrl), "", "",
            kContentTransferMethod, DeepScanAccessPoint::UPLOAD, paths,
            future.GetCallback());

    fake_files_request_handler_->UploadData();

    EXPECT_TRUE(future.Wait()) << "Scanning did not finish successfully";

    EXPECT_GE(paths.size(),
              fake_files_request_handler_->request_tokens_to_ack_final_actions()
                  .size());
    for (const auto& token_and_action :
         fake_files_request_handler_->request_tokens_to_ack_final_actions()) {
      EXPECT_FALSE(token_and_action.first.empty());
    }

    fake_files_request_handler_.reset();
    return future.Take();
  }

  std::optional<enterprise_connectors::AnalysisSettings> GetSettings() {
    auto* service =
        enterprise_connectors::ConnectorsServiceFactory::GetForBrowserContext(
            profile());
    // If the corresponding Connector policy isn't set, no scans can be
    // performed.
    if (!service) {
      return std::nullopt;
    }
    EXPECT_TRUE(service->IsConnectorEnabled(AnalysisConnector::FILE_ATTACHED));

    // Check that `url` matches the appropriate URL patterns by getting
    // settings. No settings means no matches were found.
    return service->GetAnalysisSettings(GURL(kTestUrl),
                                        AnalysisConnector::FILE_ATTACHED);
  }

  void SetDLPResponse(ContentAnalysisResponse response) {
    dlp_response_ = std::move(response);
  }

  void SetExpectedUserActionRequestsCount(uint64_t requests_count) {
    expected_user_action_requests_count_ = requests_count;
  }

  void PathFailsDeepScan(base::FilePath path,
                         ContentAnalysisResponse response) {
    failures_.insert({std::move(path), std::move(response)});
  }

  void SetScanPolicies(bool dlp, bool malware) {
    include_dlp_ = dlp;
    include_malware_ = malware;

    if (include_dlp_ && include_malware_) {
      enterprise_connectors::test::SetAnalysisConnector(
          profile_->GetPrefs(), AnalysisConnector::FILE_ATTACHED,
          kBlockingScansForDlpAndMalware);
    } else if (include_dlp_) {
      enterprise_connectors::test::SetAnalysisConnector(
          profile_->GetPrefs(), AnalysisConnector::FILE_ATTACHED,
          kBlockingScansForDlp);
    } else if (include_malware_) {
      enterprise_connectors::test::SetAnalysisConnector(
          profile_->GetPrefs(), AnalysisConnector::FILE_ATTACHED,
          kBlockingScansForMalware);
    } else {
      enterprise_connectors::test::SetAnalysisConnector(
          profile_->GetPrefs(), AnalysisConnector::FILE_ATTACHED,
          kNothingEnabled);
    }
  }

  void SetUp() override {
    BaseTest::SetUp();

    enterprise_connectors::test::SetAnalysisConnector(
        profile_->GetPrefs(), AnalysisConnector::FILE_ATTACHED,
        kBlockingScansForDlpAndMalware);

    scoped_feature_list_.InitWithFeatures(
        {
            safe_browsing::kEnhancedFieldsForSecOps,
            enterprise_connectors::kEnableCancelUploadOnContentAnalysis,
#if BUILDFLAG(IS_ANDROID)
            enterprise_connectors::kEnableFileAttachedEnterpriseScanOnClank,
#endif
        },
        {});
    histogram_tester_ = std::make_unique<base::HistogramTester>();
  }

  void FakeFileUploadCallback(
      bool is_cloud_analysis,
      ScanRequestUploadResult result,
      const base::FilePath& path,
      std::unique_ptr<BinaryUploadRequest> request,
      test::FakeFilesRequestHandler::FakeFileRequestCallback callback) {
    EXPECT_FALSE(path.empty());
    if (is_cloud_analysis) {
      EXPECT_EQ(request->device_token(), kDmToken);
    } else {
      EXPECT_EQ(request->user_action_requests_count(),
                expected_user_action_requests_count_);
      EXPECT_EQ(request->user_action_id(), kUserActionId);
      EXPECT_EQ(request->tab_title(), kTabTitle);
    }

    upload_performed_ = true;

    // Simulate a response.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), path, result,
                       ConnectorStatusCallback(path)),
        kResponseDelay);
  }

  ContentAnalysisResponse ConnectorStatusCallback(const base::FilePath& path) {
    // The path succeeds if it is not in the `failures_` maps.
    auto it = failures_.find(path);
    ContentAnalysisResponse response =
        it != failures_.end()
            ? it->second
            : test::FakeContentAnalysisDelegate::SuccessfulResponse([this]() {
                std::set<std::string> tags;
                if (include_dlp_ && !dlp_response_.has_value()) {
                  tags.insert("dlp");
                }
                if (include_malware_) {
                  tags.insert("malware");
                }
                return tags;
              }());

    if (include_dlp_ && dlp_response_.has_value()) {
      *response.add_results() = dlp_response_.value().results(0);
    }

    // Set any non empty request token.
    response.set_request_token("request_token");
    return response;
  }

  bool was_upload_performed() { return upload_performed_; }

  base::FilePath CreateLargeFile(const base::ScopedTempDir& temp_dir) {
    base::FilePath file_path = temp_dir.GetPath().AppendASCII("large.doc");
    base::File file(file_path,
                    base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
    EXPECT_TRUE(file.IsValid());
    EXPECT_TRUE(file.SetLength(kLargeFileSize));
    file.Close();
    return file_path;
  }

 private:
  ScopedSetDMToken scoped_dm_token_{
      policy::DMToken::CreateValidToken(kDmToken)};
  bool include_dlp_ = true;
  bool include_malware_ = true;

  // Paths in this map will be considered to have failed deep scan checks.
  // The actual failure response is given for each path.
  std::map<base::FilePath, ContentAnalysisResponse> failures_;

  // DLP response to ovewrite in the callback if present.
  std::optional<ContentAnalysisResponse> dlp_response_;

  // To verify user action requests count in local content analysis request is
  // set correctly.
  uint64_t expected_user_action_requests_count_ = 0;
  bool upload_performed_ = false;

 protected:
  std::unique_ptr<base::HistogramTester> histogram_tester_;
  base::WeakPtrFactory<FilesRequestHandlerTest> weak_ptr_factory_{this};
};

TEST_F(FilesRequestHandlerTest, Empty) {
  GURL url(kTestUrl);
  std::vector<base::FilePath> paths;

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(0u, results->size());
}

TEST_F(FilesRequestHandlerTest, ZeroLengthFileSucceeds) {
  GURL url(kTestUrl);

  std::vector<base::FilePath> paths =
      CreateFilesForTest({FILE_PATH_LITERAL("zerolength.doc")}, "");
  PathFailsDeepScan(
      paths[0],
      test::FakeContentAnalysisDelegate::MalwareResponse(TriggeredRule::BLOCK));

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());

  EXPECT_EQ(1u, results->size());
  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
}

TEST_F(FilesRequestHandlerTest, FileDataPositiveMalwareAndDlpVerdicts) {
  GURL url(kTestUrl);

  std::vector<base::FilePath> paths =
      CreateFilesForTest({FILE_PATH_LITERAL("foo.doc")});

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());

  EXPECT_EQ(1u, results->size());
  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
}

TEST_F(FilesRequestHandlerTest, FileDataPositiveMalwareAndDlpVerdicts2) {
  GURL url(kTestUrl);

  std::vector<base::FilePath> paths = CreateFilesForTest(
      {FILE_PATH_LITERAL("foo.doc"), FILE_PATH_LITERAL("bar.doc")});

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(2u, results->size());
  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
  EXPECT_THAT((*results)[1],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
}

TEST_F(FilesRequestHandlerTest, FileDataPositiveMalwareVerdict) {
  SetScanPolicies(/*dlp=*/false, /*malware=*/true);
  GURL url(kTestUrl);

  std::vector<base::FilePath> paths = CreateFilesForTest(
      {FILE_PATH_LITERAL("good.doc"), FILE_PATH_LITERAL("good2.doc")});

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(2u, results->size());
  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
  EXPECT_THAT((*results)[1],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
}

// Android doesn't detect encrypted archives (`FileAnalysisRequest` only runs
// the sandboxed archive analyzers on desktop), so they're uploaded as encrypted blobs
#if !BUILDFLAG(IS_ANDROID)
TEST_F(FilesRequestHandlerTest, FileIsEncrypted) {
  content::InProcessUtilityThreadHelper in_process_utility_thread_helper;

  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(), AnalysisConnector::FILE_ATTACHED,
      R"(
    {
      "service_provider": "google",
      "enable": [
        {
          "url_list": ["*"],
          "tags": ["dlp", "malware"]
        }
      ],
      "block_until_verdict": 1,
      "block_password_protected": true
    })");
  GURL url(kTestUrl);
  std::vector<base::FilePath> paths;

  base::FilePath test_zip;
  EXPECT_TRUE(base::PathService::Get(chrome::DIR_TEST_DATA, &test_zip));
  test_zip = test_zip.AppendASCII("safe_browsing")
                 .AppendASCII("download_protection")
                 .AppendASCII("encrypted.zip");
  paths.emplace_back(test_zip);

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(1u, results->size());
  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  false, FinalContentAnalysisResult::ENCRYPTED_FILES, ""));
  EXPECT_FALSE(was_upload_performed());
}
#endif  // !BUILDFLAG(IS_ANDROID)

// With a local service provider, a scan should not terminate early due to
// encryption.
#if BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)
TEST_F(FilesRequestHandlerTest, FileIsEncrypted_LocalAnalysis) {
  content::InProcessUtilityThreadHelper in_process_utility_thread_helper;

  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(), AnalysisConnector::FILE_ATTACHED,
      kLocalServiceProvider);
  GURL url(kTestUrl);
  std::vector<base::FilePath> paths;

  base::FilePath test_zip;
  EXPECT_TRUE(base::PathService::Get(chrome::DIR_TEST_DATA, &test_zip));
  test_zip = test_zip.AppendASCII("safe_browsing")
                 .AppendASCII("download_protection")
                 .AppendASCII("encrypted.zip");
  paths.emplace_back(test_zip);
  SetExpectedUserActionRequestsCount(1);

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(1u, results->size());
  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
}
#endif  // BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)

TEST_F(FilesRequestHandlerTest, FileIsEncrypted_PolicyAllows) {
  content::InProcessUtilityThreadHelper in_process_utility_thread_helper;

  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(), AnalysisConnector::FILE_ATTACHED,
      R"(
    {
      "service_provider": "google",
      "enable": [
        {
          "url_list": ["*"],
          "tags": ["dlp", "malware"]
        }
      ],
      "block_until_verdict": 1,
      "block_password_protected": false
    })");
  GURL url(kTestUrl);
  std::vector<base::FilePath> paths;

  base::FilePath test_zip;
  EXPECT_TRUE(base::PathService::Get(chrome::DIR_TEST_DATA, &test_zip));
  test_zip = test_zip.AppendASCII("safe_browsing")
                 .AppendASCII("download_protection")
                 .AppendASCII("encrypted.zip");
  paths.emplace_back(test_zip);

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(1u, results->size());
  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
  // When the resumable upload protocol is in use and the policy does not block
  // encrypted files by default, the file's metadata is uploaded for scanning.
  EXPECT_TRUE(was_upload_performed());
}

TEST_F(FilesRequestHandlerTest, FileIsLarge) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      enterprise_connectors::kEnableNewUploadSizeLimit,
      {{"max_file_size_mb", "250"}});

  content::InProcessUtilityThreadHelper in_process_utility_thread_helper;

  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(), AnalysisConnector::FILE_ATTACHED,
      R"(
    {
      "service_provider": "google",
      "enable": [
        {
          "url_list": ["*"],
          "tags": ["dlp", "malware"]
        }
      ],
      "block_until_verdict": 1,
      "block_large_files": true
    })");
  GURL url(kTestUrl);
  std::vector<base::FilePath> paths;

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  paths.emplace_back(CreateLargeFile(temp_dir));
  SetExpectedUserActionRequestsCount(1);

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(1u, results->size());
  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  false, FinalContentAnalysisResult::LARGE_FILES, ""));
  EXPECT_FALSE(was_upload_performed());
}

// With a local service provider, a scan should not terminate early due to
// size.
#if BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)
TEST_F(FilesRequestHandlerTest, FileIsLarge_LocalAnalysis) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      enterprise_connectors::kEnableNewUploadSizeLimit,
      {{"max_file_size_mb", "250"}});

  content::InProcessUtilityThreadHelper in_process_utility_thread_helper;

  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(), AnalysisConnector::FILE_ATTACHED,
      kLocalServiceProvider);
  GURL url(kTestUrl);
  std::vector<base::FilePath> paths;

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  paths.emplace_back(CreateLargeFile(temp_dir));
  SetExpectedUserActionRequestsCount(1);

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(1u, results->size());
  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
}
#endif  // BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)

TEST_F(FilesRequestHandlerTest, FileIsLarge_PolicyAllows) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      enterprise_connectors::kEnableNewUploadSizeLimit,
      {{"max_file_size_mb", "250"}});

  content::InProcessUtilityThreadHelper in_process_utility_thread_helper;

  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(), AnalysisConnector::FILE_ATTACHED,
      R"(
    {
      "service_provider": "google",
      "enable": [
        {
          "url_list": ["*"],
          "tags": ["dlp", "malware"]
        }
      ],
      "block_until_verdict": 1,
      "block_large_files": false
    })");
  GURL url(kTestUrl);
  std::vector<base::FilePath> paths;

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  paths.emplace_back(CreateLargeFile(temp_dir));
  SetExpectedUserActionRequestsCount(1);

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(1u, results->size());
  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
  // When the resumable upload protocol is in use and the policy does not block
  // large files by default, the file's metadata is uploaded for scanning.
  EXPECT_TRUE(was_upload_performed());
}

// With a local service provider, multiple file uploads should result in
// multiple analysis requests.
#if BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)
TEST_F(FilesRequestHandlerTest, MultipleFilesUpload_LocalAnalysis) {
  content::InProcessUtilityThreadHelper in_process_utility_thread_helper;

  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(), AnalysisConnector::FILE_ATTACHED,
      kLocalServiceProvider);
  GURL url(kTestUrl);
  std::vector<base::FilePath> paths = CreateFilesForTest(
      {FILE_PATH_LITERAL("good.doc"), FILE_PATH_LITERAL("good2.doc")});
  SetExpectedUserActionRequestsCount(2);

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(2u, results->size());
  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
  EXPECT_THAT((*results)[1],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
}
#endif  // BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)

TEST_F(FilesRequestHandlerTest, FileDataNegativeMalwareVerdict) {
  SetScanPolicies(/*dlp=*/false, /*malware=*/true);
  GURL url(kTestUrl);

  std::vector<base::FilePath> paths = CreateFilesForTest(
      {FILE_PATH_LITERAL("good.doc"), FILE_PATH_LITERAL("bad.doc")});
  PathFailsDeepScan(
      paths[1],
      test::FakeContentAnalysisDelegate::MalwareResponse(TriggeredRule::BLOCK));

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(2u, results->size());
  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
  EXPECT_THAT((*results)[1],
              MatchesRequestHandlerResult(
                  false, FinalContentAnalysisResult::FAILURE, "malware"));
}

TEST_F(FilesRequestHandlerTest, FileDataPositiveDlpVerdict) {
  SetScanPolicies(/*dlp=*/true, /*malware=*/false);
  GURL url(kTestUrl);

  std::vector<base::FilePath> paths = CreateFilesForTest(
      {FILE_PATH_LITERAL("good.doc"), FILE_PATH_LITERAL("good2.doc")});

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(2u, results->size());

  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));

  EXPECT_THAT((*results)[1],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
}

TEST_F(FilesRequestHandlerTest, FileDataPositiveDlpVerdictDataControls) {
  file_access::MockScopedFileAccessDelegate scoped_files_access_delegate;

  EXPECT_CALL(scoped_files_access_delegate, RequestFilesAccessForSystem)
      .WillOnce(base::test::RunOnceCallback<1>(
          file_access::ScopedFileAccess::Allowed()));

  SetScanPolicies(/*dlp=*/true, /*malware=*/false);
  GURL url(kTestUrl);

  std::vector<base::FilePath> paths = CreateFilesForTest(
      {FILE_PATH_LITERAL("good.doc"), FILE_PATH_LITERAL("good2.doc")});

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(2u, results->size());

  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));

  EXPECT_THAT((*results)[1],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
}

TEST_F(FilesRequestHandlerTest, FileDataNegativeDlpVerdict) {
  SetScanPolicies(/*dlp=*/true, /*malware=*/false);
  GURL url(kTestUrl);

  std::vector<base::FilePath> paths = CreateFilesForTest(
      {FILE_PATH_LITERAL("good.doc"), FILE_PATH_LITERAL("bad.doc")});

  PathFailsDeepScan(paths[1], test::FakeContentAnalysisDelegate::DlpResponse(
                                  ContentAnalysisResponse::Result::SUCCESS,
                                  "rule", TriggeredRule::BLOCK));

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(2u, results->size());
  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
  EXPECT_THAT((*results)[1],
              MatchesRequestHandlerResult(
                  false, FinalContentAnalysisResult::FAILURE, "dlp"));
}

TEST_F(FilesRequestHandlerTest, FileDataNegativeMalwareAndDlpVerdicts) {
  SetScanPolicies(/*dlp=*/true, /*malware=*/true);
  GURL url(kTestUrl);

  std::vector<base::FilePath> paths = CreateFilesForTest(
      {FILE_PATH_LITERAL("good.doc"), FILE_PATH_LITERAL("bad.doc")});

  PathFailsDeepScan(
      paths[1],
      test::FakeContentAnalysisDelegate::MalwareAndDlpResponse(
          TriggeredRule::BLOCK, ContentAnalysisResponse::Result::SUCCESS,
          "rule", TriggeredRule::BLOCK));

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(2u, results->size());
  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  true, FinalContentAnalysisResult::SUCCESS, ""));
  // In this case, we expect either a "malware" or a "dlp" tag.
  EXPECT_THAT(
      (*results)[1],
      testing::AnyOf(MatchesRequestHandlerResult(
                         false, FinalContentAnalysisResult::FAILURE, "malware"),
                     MatchesRequestHandlerResult(
                         false, FinalContentAnalysisResult::FAILURE, "dlp")));
}

TEST_F(FilesRequestHandlerTest, DestructorReportsCancelled) {
  enterprise_connectors::test::EventReportValidatorHelper
      event_report_validator_helper(profile_);

  GURL url(kTestUrl);
  std::vector<base::FilePath> paths = CreateFilesForTest(
      {FILE_PATH_LITERAL("foo.doc"), FILE_PATH_LITERAL("bar.doc")});

  std::optional<AnalysisSettings> settings = GetSettings();
  ASSERT_TRUE(settings.has_value());

  TestContentAnalysisInfo info(*settings, paths.size());

  using ResultFuture =
      base::test::TestFuture<std::vector<RequestHandlerResult>>;
  ResultFuture future;

  fake_files_request_handler_ = std::make_unique<test::FakeFilesRequestHandler>(
      base::BindRepeating(
          &FilesRequestHandlerTest_DestructorReportsCancelled_Test::
              FakeFileUploadCallback,
          weak_ptr_factory_.GetWeakPtr(),
          settings->cloud_or_local_settings.is_cloud_analysis()),
      /*content_analysis_info=*/&info,
      /*upload_service=*/nullptr, profile_, GURL(kTestUrl), "", "",
      kContentTransferMethod, DeepScanAccessPoint::UPLOAD, paths,
      future.GetCallback());

  base::RunLoop run_loop;

  auto validator = event_report_validator_helper.CreateValidator();
  validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::UnscannedFileEvent expected_event;
  expected_event.set_url(kTestUrl);
  expected_event.set_tab_url(kTestUrl);
  expected_event.set_source("");
  expected_event.set_destination("");
  expected_event.set_trigger(chrome::cros::reporting::proto::FILE_UPLOAD);
  expected_event.set_unscanned_reason(
      chrome::cros::reporting::proto::UnscannedFileEvent::USER_CANCELLED);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EVENT_RESULT_CANCELLED_BY_USER);
  expected_event.set_profile_user_name("test-user@chromium.org");
  expected_event.set_profile_identifier(profile_->GetPath().AsUTF8Unsafe());
  expected_event.set_content_transfer_method(
      chrome::cros::reporting::proto::CONTENT_TRANSFER_METHOD_FILE_PICKER);
  expected_event.set_content_size(7);

  std::set<std::string> expected_mimetypes = {""};
  validator.ExpectUnscannedFileEvents(
      std::move(expected_event),
      /*expected_filenames=*/{paths[0].AsUTF8Unsafe(), paths[1].AsUTF8Unsafe()},
      /*expected_sha256s=*/{"", ""},
      /*expected_scan_ids=*/{"", ""},
      /*expected_mimetypes=*/&expected_mimetypes);

  // Triggering the process
  fake_files_request_handler_->UploadData();

  // Deleting the handler while the scan is ongoing to simulate cancellation.
  fake_files_request_handler_.reset();

  run_loop.Run();

  histogram_tester_->ExpectUniqueSample(
      "Enterprise.OnFileAttach.Cancelled.BatchSize", 2, 1);
  histogram_tester_->ExpectTotalCount(
      "Enterprise.OnFileAttach.Cancelled.Duration", 1);
}

// Tests that StopFileWork() reaches the FileOpeningJob and does not disrupt the
// cancellation reporting that follows. This is the path taken when the user
// cancels from the UI: signal first, then tear down.
TEST_F(FilesRequestHandlerTest, StopFileWorkThenDestructorReportsCancelled) {
  enterprise_connectors::test::EventReportValidatorHelper
      event_report_validator_helper(profile_);

  GURL url(kTestUrl);
  std::vector<base::FilePath> paths = CreateFilesForTest(
      {FILE_PATH_LITERAL("foo.doc"), FILE_PATH_LITERAL("bar.doc")});

  std::optional<AnalysisSettings> settings = GetSettings();
  ASSERT_TRUE(settings.has_value());

  TestContentAnalysisInfo info(*settings, paths.size());

  using ResultFuture =
      base::test::TestFuture<std::vector<RequestHandlerResult>>;
  ResultFuture future;

  fake_files_request_handler_ = std::make_unique<test::FakeFilesRequestHandler>(
      base::BindRepeating(
          &FilesRequestHandlerTest_StopFileWorkThenDestructorReportsCancelled_Test::
              FakeFileUploadCallback,
          weak_ptr_factory_.GetWeakPtr(),
          settings->cloud_or_local_settings.is_cloud_analysis()),
      /*content_analysis_info=*/&info,
      /*upload_service=*/nullptr, profile_, GURL(kTestUrl), "", "",
      kContentTransferMethod, DeepScanAccessPoint::UPLOAD, paths,
      future.GetCallback());

  base::RunLoop run_loop;

  auto validator = event_report_validator_helper.CreateValidator();
  validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::UnscannedFileEvent expected_event;
  expected_event.set_url(kTestUrl);
  expected_event.set_tab_url(kTestUrl);
  expected_event.set_source("");
  expected_event.set_destination("");
  expected_event.set_trigger(chrome::cros::reporting::proto::FILE_UPLOAD);
  expected_event.set_unscanned_reason(
      chrome::cros::reporting::proto::UnscannedFileEvent::USER_CANCELLED);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EVENT_RESULT_CANCELLED_BY_USER);
  expected_event.set_profile_user_name("test-user@chromium.org");
  expected_event.set_profile_identifier(profile_->GetPath().AsUTF8Unsafe());
  expected_event.set_content_transfer_method(
      chrome::cros::reporting::proto::CONTENT_TRANSFER_METHOD_FILE_PICKER);
  expected_event.set_content_size(7);

  std::set<std::string> expected_mimetypes = {""};
  validator.ExpectUnscannedFileEvents(
      std::move(expected_event),
      /*expected_filenames=*/{paths[0].AsUTF8Unsafe(), paths[1].AsUTF8Unsafe()},
      /*expected_sha256s=*/{"", ""},
      /*expected_scan_ids=*/{"", ""},
      /*expected_mimetypes=*/&expected_mimetypes);

  fake_files_request_handler_->UploadData();

  // The user's cancel action, which must not block on the file workers.
  fake_files_request_handler_->StopFileWork();
  fake_files_request_handler_.reset();

  run_loop.Run();

  histogram_tester_->ExpectUniqueSample(
      "Enterprise.OnFileAttach.Cancelled.BatchSize", 2, 1);
}

// Tests that StopFileWork() is a no-op before UploadData() has created a
// FileOpeningJob.
TEST_F(FilesRequestHandlerTest, StopFileWorkWithoutFileOpeningJob) {
  GURL url(kTestUrl);
  std::vector<base::FilePath> paths =
      CreateFilesForTest({FILE_PATH_LITERAL("foo.doc")});

  std::optional<AnalysisSettings> settings = GetSettings();
  ASSERT_TRUE(settings.has_value());

  TestContentAnalysisInfo info(*settings, paths.size());

  using ResultFuture =
      base::test::TestFuture<std::vector<RequestHandlerResult>>;
  ResultFuture future;

  fake_files_request_handler_ = std::make_unique<test::FakeFilesRequestHandler>(
      base::BindRepeating(
          &FilesRequestHandlerTest_StopFileWorkWithoutFileOpeningJob_Test::
              FakeFileUploadCallback,
          weak_ptr_factory_.GetWeakPtr(),
          settings->cloud_or_local_settings.is_cloud_analysis()),
      /*content_analysis_info=*/&info,
      /*upload_service=*/nullptr, profile_, GURL(kTestUrl), "", "",
      kContentTransferMethod, DeepScanAccessPoint::UPLOAD, paths,
      future.GetCallback());

  fake_files_request_handler_->StopFileWork();

  EXPECT_FALSE(future.IsReady());
  fake_files_request_handler_.reset();
}

TEST_F(FilesRequestHandlerTest, DestructorReportsCancelled_FileDeleted) {
  enterprise_connectors::test::EventReportValidatorHelper
      event_report_validator_helper(profile_);

  GURL url(kTestUrl);
  std::vector<base::FilePath> paths = CreateFilesForTest(
      {FILE_PATH_LITERAL("foo.doc"), FILE_PATH_LITERAL("bar.doc")});

  std::optional<AnalysisSettings> settings = GetSettings();
  ASSERT_TRUE(settings.has_value());

  TestContentAnalysisInfo info(*settings, paths.size());

  using ResultFuture =
      base::test::TestFuture<std::vector<RequestHandlerResult>>;
  ResultFuture future;

  fake_files_request_handler_ = std::make_unique<test::FakeFilesRequestHandler>(
      base::BindRepeating(
          &FilesRequestHandlerTest_DestructorReportsCancelled_FileDeleted_Test::
              FakeFileUploadCallback,
          weak_ptr_factory_.GetWeakPtr(),
          settings->cloud_or_local_settings.is_cloud_analysis()),
      /*content_analysis_info=*/&info,
      /*upload_service=*/nullptr, profile_, GURL(kTestUrl), "", "",
      kContentTransferMethod, DeepScanAccessPoint::UPLOAD, paths,
      future.GetCallback());

  base::RunLoop run_loop;

  auto validator = event_report_validator_helper.CreateValidator();
  validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::UnscannedFileEvent expected_event;
  expected_event.set_url(kTestUrl);
  expected_event.set_tab_url(kTestUrl);
  expected_event.set_source("");
  expected_event.set_destination("");
  expected_event.set_trigger(chrome::cros::reporting::proto::FILE_UPLOAD);
  expected_event.set_unscanned_reason(
      chrome::cros::reporting::proto::UnscannedFileEvent::USER_CANCELLED);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EVENT_RESULT_CANCELLED_BY_USER);
  expected_event.set_profile_user_name("test-user@chromium.org");
  expected_event.set_profile_identifier(profile_->GetPath().AsUTF8Unsafe());
  expected_event.set_content_transfer_method(
      chrome::cros::reporting::proto::CONTENT_TRANSFER_METHOD_FILE_PICKER);
  expected_event.set_content_size(0);

  std::set<std::string> expected_mimetypes = {""};
  validator.ExpectUnscannedFileEvents(
      std::move(expected_event),
      /*expected_filenames=*/{paths[0].AsUTF8Unsafe(), paths[1].AsUTF8Unsafe()},
      /*expected_sha256s=*/{"", ""},
      /*expected_scan_ids=*/{"", ""},
      /*expected_mimetypes=*/&expected_mimetypes);

  // Triggering the process
  fake_files_request_handler_->UploadData();

  // Delete the files from disk to simulate fetching failure.
  base::DeleteFile(paths[0]);
  base::DeleteFile(paths[1]);

  // Deleting the handler while the scan is ongoing to simulate cancellation.
  fake_files_request_handler_.reset();

  run_loop.Run();

  histogram_tester_->ExpectUniqueSample(
      "Enterprise.OnFileAttach.Cancelled.BatchSize", 2, 1);
  histogram_tester_->ExpectTotalCount(
      "Enterprise.OnFileAttach.Cancelled.Duration", 1);
}

TEST_F(FilesRequestHandlerTest, NoDelay) {
  // Tests that scanning results are independent of block_until_verdict.
  // Note that this behavior is different compared to the
  // ContentAnalysisDelegateUnittest which checks that the Delegate allows
  // access to all data for block_until_verdict==0.
  enterprise_connectors::test::SetAnalysisConnector(
      profile_->GetPrefs(), AnalysisConnector::FILE_ATTACHED,
      R"(
    {
      "service_provider": "google",
      "enable": [
        {
          "url_list": ["*"],
          "tags": ["dlp", "malware"]
        }
      ],
      "block_until_verdict": 0
    })");
  GURL url(kTestUrl);

  std::vector<base::FilePath> paths =
      CreateFilesForTest({FILE_PATH_LITERAL("foo_fail_malware_0.doc"),
                          FILE_PATH_LITERAL("foo_fail_malware_1.doc"),
                          FILE_PATH_LITERAL("foo_fail_malware_2.doc"),
                          FILE_PATH_LITERAL("foo_fail_dlp_status.doc"),
                          FILE_PATH_LITERAL("foo_fail_dlp_rule.doc")});

  // Mark all files and text with failed scans.
  SetDLPResponse(test::FakeContentAnalysisDelegate::DlpResponse(
      ContentAnalysisResponse::Result::SUCCESS, "rule", TriggeredRule::BLOCK));
  PathFailsDeepScan(
      paths[0],
      test::FakeContentAnalysisDelegate::MalwareResponse(TriggeredRule::BLOCK));
  PathFailsDeepScan(
      paths[1],
      test::FakeContentAnalysisDelegate::MalwareResponse(TriggeredRule::WARN));
  PathFailsDeepScan(
      paths[2],
      test::FakeContentAnalysisDelegate::MalwareResponse(TriggeredRule::BLOCK));
  PathFailsDeepScan(paths[3], test::FakeContentAnalysisDelegate::DlpResponse(
                                  ContentAnalysisResponse::Result::FAILURE, "",
                                  TriggeredRule::REPORT_ONLY));
  PathFailsDeepScan(paths[4], test::FakeContentAnalysisDelegate::DlpResponse(
                                  ContentAnalysisResponse::Result::SUCCESS,
                                  "dlp", TriggeredRule::BLOCK));

  auto results = ScanUpload(paths);
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ(5u, results->size());

  EXPECT_THAT((*results)[0],
              MatchesRequestHandlerResult(
                  false, FinalContentAnalysisResult::FAILURE, "malware"));
  // Dlp response (block) should overrule malware response (warning).
  EXPECT_THAT((*results)[1],
              MatchesRequestHandlerResult(
                  false, FinalContentAnalysisResult::FAILURE, "dlp"));
  EXPECT_THAT((*results)[2],
              MatchesRequestHandlerResult(
                  false, FinalContentAnalysisResult::FAILURE, "malware"));
  EXPECT_THAT((*results)[3],
              MatchesRequestHandlerResult(
                  false, FinalContentAnalysisResult::FAILURE, "dlp"));
  EXPECT_THAT((*results)[4],
              MatchesRequestHandlerResult(
                  false, FinalContentAnalysisResult::FAILURE, "dlp"));
}

}  // namespace enterprise_connectors
