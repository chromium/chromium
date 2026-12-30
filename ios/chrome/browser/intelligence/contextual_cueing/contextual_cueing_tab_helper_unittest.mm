// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_tab_helper.h"

#import <array>
#import <memory>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/files/file_path.h"
#import "base/functional/bind.h"
#import "base/memory/scoped_refptr.h"
#import "base/metrics/field_trial_params.h"
#import "base/metrics/metrics_hashes.h"
#import "base/run_loop.h"
#import "base/scoped_observation.h"
#import "base/strings/stringprintf.h"
#import "base/strings/utf_string_conversions.h"
#import "base/task/cancelable_task_tracker.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "base/test/values_test_util.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/contextual_cueing/contextual_cueing_enums.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/history/core/browser/history_backend.h"
#import "components/history/core/browser/history_db_task.h"
#import "components/history/core/browser/history_service.h"
#import "components/history/core/browser/history_types.h"
#import "components/history/core/browser/sync/history_backend_for_sync.h"
#import "components/infobars/core/confirm_infobar_delegate.h"
#import "components/infobars/core/infobar.h"
#import "components/infobars/core/infobar_manager.h"
#import "components/optimization_guide/core/delivery/test_optimization_guide_model_provider.h"
#import "components/optimization_guide/core/feature_registry/feature_registration.h"
#import "components/optimization_guide/core/model_execution/remote_model_executor.h"
#import "components/optimization_guide/core/model_quality/model_quality_log_entry.h"
#import "components/optimization_guide/core/optimization_guide_proto_util.h"
#import "components/optimization_guide/proto/features/contextual_cueing.pb.h"
#import "components/page_content_annotations/core/page_content_annotation_type.h"
#import "components/prefs/pref_service.h"
#import "components/private_insights/events/contextual_cue_log_event.pb.h"
#import "components/private_insights/private_insights_service.h"
#import "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/sync/service/sync_service.h"
#import "components/sync/service/sync_user_settings.h"
#import "components/sync/test/test_sync_service.h"
#import "components/ukm/ios/ukm_url_recorder.h"
#import "components/ukm/test_ukm_recorder.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/model/fake_gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cue_infobar_delegate.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_cap_tracker_service_factory.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_prefs.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/features.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/on_device_category_classifier/in_process_category_classification_service.h"
#import "ios/chrome/browser/intelligence/on_device_category_classifier/in_process_category_classification_service_factory.h"
#import "ios/chrome/browser/intelligence/on_device_category_classifier/on_device_page_classification_service.h"
#import "ios/chrome/browser/intelligence/on_device_category_classifier/on_device_page_classification_service_factory.h"
#import "ios/chrome/browser/intelligence/page_classification/features.h"
#import "ios/chrome/browser/intelligence/page_classification/page_classification_service.h"
#import "ios/chrome/browser/intelligence/page_classification/page_classification_service_factory.h"
#import "ios/chrome/browser/location_bar/badge/model/badge_type.h"
#import "ios/chrome/browser/location_bar/badge/model/location_bar_badge_configuration.h"
#import "ios/chrome/browser/optimization_guide/model/fake_optimization_guide_service.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/private_insights/model/features.h"
#import "ios/chrome/browser/private_insights/model/private_insights_service_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/location_bar_badge_commands.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state_id.h"
#import "services/metrics/public/cpp/metrics_utils.h"
#import "services/metrics/public/cpp/ukm_builders.h"
#import "services/metrics/public/cpp/ukm_source_id.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

namespace contextual_cueing {

namespace {

std::unique_ptr<KeyedService> BuildFakeGeminiService(ProfileIOS& profile) {
  auto fake_service = std::make_unique<FakeGeminiService>();
  fake_service->SetIsEligible(true);
  return fake_service;
}

std::unique_ptr<KeyedService> BuildTestInProcessClassificationService(
    ProfileIOS& profile) {
  static base::NoDestructor<
      optimization_guide::TestOptimizationGuideModelProvider>
      test_model_provider;
  return std::make_unique<InProcessCategoryClassificationService>(
      test_model_provider.get());
}

class FakeOnDevicePageClassificationService
    : public OnDevicePageClassificationService {
 public:
  explicit FakeOnDevicePageClassificationService(
      InProcessCategoryClassificationService* in_process_classifier)
      : OnDevicePageClassificationService(in_process_classifier) {}
  ~FakeOnDevicePageClassificationService() override = default;

  void ClassifyWebState(web::WebState* web_state,
                        PageClassificationCallback callback) override {
    last_classified_web_state_id_ =
        web_state ? web_state->GetUniqueIdentifier() : web::WebStateID();
    pending_callback_ = std::move(callback);
    if (auto_respond_) {
      RespondWithCategories(canned_categories_);
    }
  }

  void CancelClassification(web::WebState* web_state) override {
    if (web_state) {
      cancelled_web_state_ids_.push_back(web_state->GetUniqueIdentifier());
    }
    pending_callback_.Reset();
  }

  void SetCannedCategories(
      std::optional<std::vector<page_content_annotations::Category>>
          categories) {
    canned_categories_ = std::move(categories);
  }

  void RespondWithCategories(
      const std::optional<std::vector<page_content_annotations::Category>>&
          categories) {
    if (pending_callback_) {
      std::move(pending_callback_).Run(categories);
    }
  }

  void Shutdown() override {
    last_classified_web_state_id_ = web::WebStateID();
    cancelled_web_state_ids_.clear();
    pending_callback_.Reset();
    OnDevicePageClassificationService::Shutdown();
  }

  void set_auto_respond(bool auto_respond) { auto_respond_ = auto_respond; }

  web::WebStateID last_classified_web_state_id_;
  std::vector<web::WebStateID> cancelled_web_state_ids_;
  PageClassificationCallback pending_callback_;
  bool auto_respond_ = true;
  std::optional<std::vector<page_content_annotations::Category>>
      canned_categories_;
};

std::unique_ptr<KeyedService> BuildTestPageClassificationService(
    ProfileIOS& profile) {
  InProcessCategoryClassificationService* in_process_service =
      InProcessCategoryClassificationServiceFactory::GetForProfile(profile);
  return std::make_unique<FakeOnDevicePageClassificationService>(
      in_process_service);
}

class FakePageClassificationService : public PageClassificationService {
 public:
  FakePageClassificationService() = default;
  ~FakePageClassificationService() override = default;

  void ClassifyWebState(web::WebState* web_state,
                        PageClassificationCallback callback) override {
    last_classified_web_state_id_ =
        web_state ? web_state->GetUniqueIdentifier() : web::WebStateID();
    pending_callback_ = std::move(callback);
    if (auto_respond_) {
      RespondWithResult(canned_result_);
    }
  }

  void CancelClassification(web::WebState* web_state) override {
    if (web_state) {
      cancelled_web_state_ids_.push_back(web_state->GetUniqueIdentifier());
    }
    pending_callback_.Reset();
  }

  void SetCannedResult(PageClassificationResult result) {
    canned_result_ = std::move(result);
  }

  void RespondWithResult(const PageClassificationResult& result) {
    if (pending_callback_) {
      std::move(pending_callback_).Run(result);
    }
  }

  void Shutdown() override {
    last_classified_web_state_id_ = web::WebStateID();
    cancelled_web_state_ids_.clear();
    pending_callback_.Reset();
    PageClassificationService::Shutdown();
  }

  void set_auto_respond(bool auto_respond) { auto_respond_ = auto_respond; }

  web::WebStateID last_classified_web_state_id_;
  std::vector<web::WebStateID> cancelled_web_state_ids_;
  PageClassificationCallback pending_callback_;
  bool auto_respond_ = true;
  PageClassificationResult canned_result_;
};

class TestOptimizationGuideService : public FakeOptimizationGuideService {
 public:
  using FakeOptimizationGuideService::FakeOptimizationGuideService;

  void ExecuteModel(
      optimization_guide::ModelBasedCapabilityKey feature,
      const google::protobuf::MessageLite& request_metadata,
      const optimization_guide::ModelExecutionOptions& options,
      optimization_guide::OptimizationGuideModelExecutionResultCallback
          callback) override {
    last_service_type_ = options.service_type;
    last_request_ =
        static_cast<const optimization_guide::proto::ContextualCueingRequest&>(
            request_metadata);
    FakeOptimizationGuideService::ExecuteModel(feature, request_metadata,
                                               options, std::move(callback));
  }

  std::optional<optimization_guide::ModelExecutionServiceType>
  last_service_type() const {
    return last_service_type_;
  }

  const std::optional<optimization_guide::proto::ContextualCueingRequest>&
  last_request() const {
    return last_request_;
  }

 private:
  std::optional<optimization_guide::ModelExecutionServiceType>
      last_service_type_;
  std::optional<optimization_guide::proto::ContextualCueingRequest>
      last_request_;
};

std::unique_ptr<KeyedService> CreateFakeOptimizationGuideService(
    ProfileIOS& profile) {
  return std::make_unique<TestOptimizationGuideService>(
      profile.GetProtoDatabaseProvider(), profile.GetStatePath(),
      profile.IsOffTheRecord(), "en",
      base::WeakPtr<optimization_guide::OptimizationGuideStore>(),
      profile.GetPrefs(), nullptr, nullptr,
      IdentityManagerFactory::GetForProfile(profile));
}

class TestCueingObserver : public ContextualCueingTabHelper::Observer {
 public:
  void OnPageClassificationCompleted(
      ContextualCueingTabHelper* tab_helper,
      const std::optional<std::vector<page_content_annotations::Category>>&
          categories) override {
    notified_tab_helper_ = tab_helper;
    notified_categories_ = categories;
    call_count_++;
  }

  void OnContextualCueReceived(
      ContextualCueingTabHelper* tab_helper,
      const std::optional<optimization_guide::proto::ContextualCue>& cue)
      override {
    notified_tab_helper_ = tab_helper;
    notified_cue_ = cue;
    cue_call_count_++;
  }

  void OnContextualCueInvalidated(
      ContextualCueingTabHelper* tab_helper) override {
    notified_tab_helper_ = tab_helper;
    invalidated_call_count_++;
  }

  raw_ptr<ContextualCueingTabHelper> notified_tab_helper_ = nullptr;
  std::optional<std::vector<page_content_annotations::Category>>
      notified_categories_;
  std::optional<optimization_guide::proto::ContextualCue> notified_cue_;
  int call_count_ = 0;
  int cue_call_count_ = 0;
  int invalidated_call_count_ = 0;
};

class FakeContextualCueingDelegate
    : public ContextualCueingTabHelper::Delegate {
 public:
  std::vector<ContextualCueingTabHelper::BackgroundTabContext>
  GetEligibleBackgroundTabs(web::WebState* active_web_state,
                            size_t max_tabs) override {
    return background_tabs_;
  }

  void SetBackgroundTabs(
      std::vector<ContextualCueingTabHelper::BackgroundTabContext>
          background_tabs) {
    background_tabs_ = std::move(background_tabs);
  }

 private:
  std::vector<ContextualCueingTabHelper::BackgroundTabContext> background_tabs_;
};

optimization_guide::proto::ContextualCueingResponse CreateTestCueResponse(
    const std::string& anchored_message_text,
    const std::string& action_text,
    const std::string& prompt = "Summarize this page") {
  optimization_guide::proto::ContextualCueingResponse response;
  optimization_guide::proto::ContextualCue* cue =
      response.add_contextual_cues();
  cue->mutable_gemini_in_chrome_surface()->set_prompt(prompt);
  cue->mutable_anchored_message_cue()->set_anchored_message_text(
      anchored_message_text);
  cue->mutable_anchored_message_cue()->set_action_text(action_text);
  return response;
}

std::unique_ptr<KeyedService> CreateTestTracker(ProfileIOS& context) {
  auto tracker = std::make_unique<
      testing::NiceMock<feature_engagement::test::MockTracker>>();
  ON_CALL(*tracker, WouldTriggerHelpUI(testing::Ref(
                        feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillByDefault(testing::Return(true));
  ON_CALL(*tracker, ShouldTriggerHelpUI(testing::Ref(
                        feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillByDefault(testing::Return(true));
  return tracker;
}

// Returns the `kGeminiContextualSuggestionsCues` params the tests run with.
base::FieldTrialParams CreateCuesFeatureParams() {
  return {{kGeminiContextualSuggestionsCuesOnDeviceClassifierParam, "true"},
          {kGeminiContextualSuggestionsCuesServerModelExecutionParam, "true"}};
}

}  // namespace

class ContextualCueingTabHelperTest : public PlatformTest {
 protected:
  explicit ContextualCueingTabHelperTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::SYSTEM_TIME)
      : task_environment_(time_source) {}

  void SetUp() override {
    PlatformTest::SetUp();
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{kGeminiContextualSuggestionsCues, CreateCuesFeatureParams()},
         {kPageActionMenu, {}}},
        {});

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(feature_engagement::TrackerFactory::GetInstance(),
                              base::BindOnce(&CreateTestTracker));
    builder.AddTestingFactory(GeminiServiceFactory::GetInstance(),
                              base::BindOnce(&BuildFakeGeminiService));
    builder.AddTestingFactory(
        InProcessCategoryClassificationServiceFactory::GetInstance(),
        base::BindOnce(&BuildTestInProcessClassificationService));
    builder.AddTestingFactory(
        OnDevicePageClassificationServiceFactory::GetInstance(),
        base::BindOnce(&BuildTestPageClassificationService));
    builder.AddTestingFactory(
        PageClassificationServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<FakePageClassificationService>));
    builder.AddTestingFactory(
        ContextualCueingCapTrackerServiceFactory::GetInstance(),
        ContextualCueingCapTrackerServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        base::BindOnce(&CreateFakeOptimizationGuideService));
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    builder.AddTestingFactory(ios::HistoryServiceFactory::GetInstance(),
                              ios::HistoryServiceFactory::GetDefaultFactory());
    AddTestingFactories(builder);
    profile_ = std::move(builder).Build();

    fake_opt_guide_service_ = static_cast<TestOptimizationGuideService*>(
        OptimizationGuideServiceFactory::GetForProfile(profile_.get()));
    fake_page_classification_service_ =
        static_cast<FakeOnDevicePageClassificationService*>(
            OnDevicePageClassificationServiceFactory::GetForProfile(
                profile_.get()));
    fake_page_classification_vertical_service_ =
        static_cast<FakePageClassificationService*>(
            PageClassificationServiceFactory::GetForProfile(profile_.get()));
    mock_tracker_ = static_cast<feature_engagement::test::MockTracker*>(
        feature_engagement::TrackerFactory::GetForProfile(profile_.get()));

    auto* sync_service = static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(profile_.get()));
    sync_service->GetUserSettings()->SetSelectedTypes(
        /*sync_everything=*/true, syncer::UserSelectableTypeSet::All());

    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile_.get());
    AccountInfo account_info = signin::MakePrimaryAccountAvailable(
        identity_manager, "user@gmail.com", signin::ConsentLevel::kSignin);
    AccountCapabilitiesTestMutator mutator(&account_info);
    mutator.set_can_use_model_execution_features(true);
    mutator.set_can_use_gemini_in_chrome(true);
    signin::UpdateAccountInfoForAccount(identity_manager, account_info);

    // The consented-users tier is the only one enabled by default, so the
    // baseline test user must have accepted the Gemini consent.
    profile_->GetPrefs()->SetBoolean(prefs::kIOSBwgConsent, true);

    web_state_ = std::make_unique<web::FakeWebState>();
    web_state_->SetBrowserState(profile_.get());
    web_state_->WasShown();
  }

  void TearDown() override {
    history_task_tracker_.TryCancelAll();
    web_state_.reset();
    fake_page_classification_vertical_service_ = nullptr;
    fake_page_classification_service_ = nullptr;
    fake_opt_guide_service_ = nullptr;
    mock_tracker_ = nullptr;
    profile_.reset();
    PlatformTest::TearDown();
  }

  // Lets subclasses add testing factories before `profile_` is built.
  virtual void AddTestingFactories(TestProfileIOS::Builder& builder) {}

  void OnPageClassified(
      ContextualCueingTabHelper* tab_helper,
      const GURL& url,
      const std::vector<page_content_annotations::Category>& categories) {
    fake_page_classification_service_->SetCannedCategories(categories);
    tab_helper->PageLoaded(web_state_.get(),
                           web::PageLoadCompletionStatus::SUCCESS);
  }

  void NotifyContextualCueReceived(
      ContextualCueingTabHelper* tab_helper,
      const std::optional<optimization_guide::proto::ContextualCue>& cue) {
    tab_helper->NotifyContextualCueReceived(cue);
  }

  void CancelClassification(ContextualCueingTabHelper* tab_helper) {
    tab_helper->CancelClassification();
  }

  void SetCueState(
      ContextualCueingTabHelper* tab_helper,
      ContextualCueUiType ui_type,
      std::optional<page_content_annotations::CategoryType> category) {
    tab_helper->cue_ui_type_ = ui_type;
    tab_helper->active_category_type_ = category;
  }

  // Simulates the model execution request issued for `url` completing with
  // `response`, bypassing the fake service so the test can interleave state
  // changes between the request and its response.
  void OnModelExecutionResponseReceived(
      ContextualCueingTabHelper* tab_helper,
      const GURL& url,
      const optimization_guide::proto::ContextualCueingResponse& response) {
    tab_helper->OnModelExecutionResponseReceived(
        url, ukm::GetSourceIdForWebStateDocument(web_state_.get()),
        optimization_guide::OptimizationGuideModelExecutionResult(
            optimization_guide::AnyWrapProto(response),
            /*execution_info=*/nullptr),
        /*log_entry=*/nullptr);
  }

  // Returns a cue with all fields required to present the infobar banner.
  optimization_guide::proto::ContextualCue CreatePresentableCue() {
    optimization_guide::proto::ContextualCue cue;
    cue.mutable_gemini_in_chrome_surface()->set_prompt("Summarize this page");
    cue.mutable_anchored_message_cue()->set_anchored_message_text("Summarize?");
    cue.mutable_anchored_message_cue()->set_action_text("Summarize");
    return cue;
  }

  // Re-initializes `scoped_feature_list` with the fixture's default cueing
  // params plus `extra_params`, so tests can override individual params (e.g.
  // audience tiers) without losing the classifier and model execution setup.
  void InitFeatureListWithExtraParams(
      base::test::ScopedFeatureList& scoped_feature_list,
      base::FieldTrialParams extra_params) {
    extra_params[kGeminiContextualSuggestionsCuesOnDeviceClassifierParam] =
        "true";
    extra_params[kGeminiContextualSuggestionsCuesServerModelExecutionParam] =
        "true";
    scoped_feature_list.InitWithFeaturesAndParameters(
        {{kGeminiContextualSuggestionsCues, extra_params},
         {kPageActionMenu, {}}},
        {});
  }

  void AddLocalVisit(history::HistoryService* history_service,
                     const GURL& url,
                     const std::u16string& title,
                     base::Time visit_time,
                     bool is_known_to_sync = true) {
    class AddLocalVisitTask : public history::HistoryDBTask {
     public:
      AddLocalVisitTask(const GURL& url,
                        const std::u16string& title,
                        base::Time visit_time,
                        bool is_known_to_sync)
          : url_(url),
            title_(title),
            visit_time_(visit_time),
            is_known_to_sync_(is_known_to_sync) {}

      bool RunOnDBThread(history::HistoryBackend* backend,
                         history::HistoryDatabase* db) override {
        history::URLRow url_row(url_);
        url_row.set_title(title_);
        url_row.set_visit_count(1);
        url_row.set_last_visit(visit_time_);
        backend->AddPagesWithDetails({url_row}, history::SOURCE_BROWSED);
        if (is_known_to_sync_) {
          history::VisitRow visit_row;
          if (backend->GetLastVisitByTime(visit_time_, &visit_row)) {
            static_cast<history::HistoryBackendForSync*>(backend)
                ->MarkVisitAsKnownToSync(visit_row.visit_id);
          }
        }
        return true;
      }

      void DoneRunOnMainThread() override {}

     private:
      GURL url_;
      std::u16string title_;
      base::Time visit_time_;
      bool is_known_to_sync_;
    };
    history_service->ScheduleDBTask(
        FROM_HERE,
        std::make_unique<AddLocalVisitTask>(url, title, visit_time,
                                            is_known_to_sync),
        &history_task_tracker_);
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  base::CancelableTaskTracker history_task_tracker_;
  raw_ptr<TestOptimizationGuideService> fake_opt_guide_service_ = nullptr;
  raw_ptr<FakeOnDevicePageClassificationService>
      fake_page_classification_service_ = nullptr;
  raw_ptr<FakePageClassificationService>
      fake_page_classification_vertical_service_ = nullptr;
  raw_ptr<feature_engagement::test::MockTracker> mock_tracker_ = nullptr;
  std::unique_ptr<web::FakeWebState> web_state_;
};

// Tests that the tab helper can be created and retrieved.
TEST_F(ContextualCueingTabHelperTest, CreateAndRetrieve) {
  EXPECT_EQ(ContextualCueingTabHelper::FromWebState(web_state_.get()), nullptr);

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());

  EXPECT_NE(ContextualCueingTabHelper::FromWebState(web_state_.get()), nullptr);
}

// Tests that classification is ignored for off-the-record profiles.
TEST_F(ContextualCueingTabHelperTest, IgnoresOffTheRecordProfile) {
  ProfileIOS* otr_profile = profile_->GetOffTheRecordProfile();
  auto otr_web_state = std::make_unique<web::FakeWebState>();
  otr_web_state->SetBrowserState(otr_profile);
  otr_web_state->SetCurrentURL(GURL("https://example.com"));
  otr_web_state->WasShown();

  ContextualCueingTabHelper::CreateForWebState(otr_web_state.get());
  auto* tab_helper =
      ContextualCueingTabHelper::FromWebState(otr_web_state.get());

  tab_helper->PageLoaded(otr_web_state.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_FALSE(tab_helper->GetCategories().has_value());
}

// Tests that classification is ignored for non-HTTP/HTTPS URLs.
TEST_F(ContextualCueingTabHelperTest, IgnoresNonHttpUrls) {
  web_state_->SetCurrentURL(GURL("chrome://version"));

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_FALSE(tab_helper->GetCategories().has_value());
}

// Tests that cancelling classification does not instantiate the classification
// services when they have not been created yet.
TEST_F(ContextualCueingTabHelperTest,
       CancelClassificationDoesNotCreateServices) {
  // Use a separate profile because `SetUp()` eagerly creates the services.
  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(GeminiServiceFactory::GetInstance(),
                            base::BindOnce(&BuildFakeGeminiService));
  builder.AddTestingFactory(
      InProcessCategoryClassificationServiceFactory::GetInstance(),
      base::BindOnce(&BuildTestInProcessClassificationService));
  std::unique_ptr<TestProfileIOS> profile = std::move(builder).Build();
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile.get());
  ContextualCueingTabHelper::CreateForWebState(&web_state);
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(&web_state);

  CancelClassification(tab_helper);

  EXPECT_FALSE(OnDevicePageClassificationServiceFactory::GetForProfileIfExists(
      profile.get()));
  EXPECT_FALSE(
      PageClassificationServiceFactory::GetForProfileIfExists(profile.get()));
}

// Tests that navigation resets classification state.
TEST_F(ContextualCueingTabHelperTest, NavigationResetsState) {
  web_state_->SetCurrentURL(GURL("https://example.com/page1"));
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  web::FakeNavigationContext nav_context;
  nav_context.SetUrl(GURL("https://example.com/page2"));
  nav_context.SetHasCommitted(true);
  nav_context.SetIsSameDocument(false);
  tab_helper->DidFinishNavigation(web_state_.get(), &nav_context);

  EXPECT_FALSE(tab_helper->GetCategories().has_value());

  tab_helper->RemoveObserver(&observer);
}

// Tests that hiding a tab cancels classification.
TEST_F(ContextualCueingTabHelperTest, WasHiddenCancelsClassification) {
  web_state_->SetCurrentURL(GURL("https://example.com"));
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  tab_helper->WasHidden(web_state_.get());
  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  EXPECT_EQ(fake_page_classification_service_->cancelled_web_state_ids_.size(),
            1u);
  EXPECT_EQ(fake_page_classification_service_->cancelled_web_state_ids_[0],
            web_state_->GetUniqueIdentifier());
  EXPECT_EQ(fake_page_classification_vertical_service_->cancelled_web_state_ids_
                .size(),
            1u);
  EXPECT_EQ(
      fake_page_classification_vertical_service_->cancelled_web_state_ids_[0],
      web_state_->GetUniqueIdentifier());
}

// Tests successful model execution flow with a valid contextual cue response.
TEST_F(ContextualCueingTabHelperTest, ModelExecutionSuccessFlow) {
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  auto response = CreateTestCueResponse("Buy now", "Explore deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};

  OnPageClassified(tab_helper, test_url, categories);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  EXPECT_TRUE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(tab_helper->GetContextualCue()
                ->anchored_message_cue()
                .anchored_message_text(),
            "Buy now");
  EXPECT_EQ(
      tab_helper->GetContextualCue()->anchored_message_cue().action_text(),
      "Explore deals");
  EXPECT_EQ(observer.cue_call_count_, 1);

  tab_helper->RemoveObserver(&observer);
}

// Tests that model execution response with an empty prompt does not present a
// cue.
TEST_F(ContextualCueingTabHelperTest,
       ModelExecutionEmptyPromptDoesNotPresentCue) {
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  auto response =
      CreateTestCueResponse("Buy now", "Explore deals", /*prompt=*/"");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};

  OnPageClassified(tab_helper, test_url, categories);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.cue_call_count_ == 1; }));

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.cue_call_count_, 1);
  EXPECT_FALSE(observer.notified_cue_.has_value());

  tab_helper->RemoveObserver(&observer);
}

// Tests that classification with scores below the threshold does not trigger
// model execution.
TEST_F(ContextualCueingTabHelperTest,
       SubThresholdClassificationDoesNotCallMES) {
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  auto response = CreateTestCueResponse("Buy now", "Explore deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.20f}};

  OnPageClassified(tab_helper, test_url, categories);

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.cue_call_count_, 0);

  tab_helper->RemoveObserver(&observer);
}

// Tests that history sync disabled prevents Model Execution Service request.
TEST_F(ContextualCueingTabHelperTest, HistorySyncOffBlocksMES) {
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  // Turn off history sync.
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  sync_service->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, syncer::UserSelectableTypeSet());

  auto response = CreateTestCueResponse("Buy now", "Explore deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.90f}};

  OnPageClassified(tab_helper, test_url, categories);

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.cue_call_count_, 0);

  tab_helper->RemoveObserver(&observer);
}

// Tests that age restricted users do not trigger Model Execution Service.
TEST_F(ContextualCueingTabHelperTest, AgeRestrictionBlocksMES) {
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  // Set user as age restricted.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_.get());
  AccountInfo account_info = identity_manager->FindExtendedAccountInfo(
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin));
  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_can_use_model_execution_features(false);
  signin::UpdateAccountInfoForAccount(identity_manager, account_info);

  auto response = CreateTestCueResponse("Buy now", "Explore deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};

  OnPageClassified(tab_helper, test_url, categories);

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.cue_call_count_, 0);

  tab_helper->RemoveObserver(&observer);
}

// Tests that empty or invalid cues returned by MES are handled gracefully.
TEST_F(ContextualCueingTabHelperTest, EmptyCuesResponseHandledGracefully) {
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  // Response with no cues.
  optimization_guide::proto::ContextualCueingResponse response;
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};

  OnPageClassified(tab_helper, test_url, categories);

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.cue_call_count_, 0);

  tab_helper->RemoveObserver(&observer);
}

// Tests that recording cue presentation, dismissal, and click works via
// TabHelper public API.
TEST_F(ContextualCueingTabHelperTest, RecordCueInteractions) {
  web_state_->SetCurrentURL(GURL("https://example.com/store/item1"));
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  EXPECT_CALL(*mock_tracker_,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(tab_helper->BeginCuePresentation());

  EXPECT_CALL(*mock_tracker_,
              Dismissed(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .Times(1);
  tab_helper->RecordCueDismissed();

  EXPECT_CALL(*mock_tracker_,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(tab_helper->BeginCuePresentation());

  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSGeminiContextualCueChipUsed))
      .Times(1);
  EXPECT_CALL(*mock_tracker_,
              Dismissed(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .Times(1);
  tab_helper->RecordCueClicked();
}

// Tests that WasShown triggers classification for loaded pages if not yet
// classified.
TEST_F(ContextualCueingTabHelperTest, WasShownTriggersClassification) {
  web_state_->SetCurrentURL(GURL("https://example.com/item"));
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  tab_helper->WasShown(web_state_.get());
  EXPECT_EQ(fake_page_classification_service_->last_classified_web_state_id_,
            web_state_->GetUniqueIdentifier());
}

// Tests that navigation invalidates cues and notifies observers.
TEST_F(ContextualCueingTabHelperTest, NavigationNotifiesObserverInvalidation) {
  const GURL test_url("https://example.com/page1");
  web_state_->SetCurrentURL(test_url);

  auto response = CreateTestCueResponse("Buy now", "Explore deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};

  OnPageClassified(tab_helper, test_url, categories);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));
  EXPECT_TRUE(tab_helper->GetContextualCue().has_value());

  web::FakeNavigationContext nav_context;
  nav_context.SetUrl(GURL("https://example.com/page2"));
  nav_context.SetHasCommitted(true);
  nav_context.SetIsSameDocument(false);
  tab_helper->DidFinishNavigation(web_state_.get(), &nav_context);

  EXPECT_EQ(observer.invalidated_call_count_, 1);
  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());

  tab_helper->RemoveObserver(&observer);
}

// Tests that navigation without an active cue does not notify observers.
TEST_F(ContextualCueingTabHelperTest,
       NavigationWithoutCueDoesNotNotifyInvalidation) {
  web_state_->SetCurrentURL(GURL("https://example.com/page1"));
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  web::FakeNavigationContext nav_context;
  nav_context.SetUrl(GURL("https://example.com/page2"));
  nav_context.SetHasCommitted(true);
  nav_context.SetIsSameDocument(false);
  tab_helper->DidFinishNavigation(web_state_.get(), &nav_context);

  EXPECT_EQ(observer.invalidated_call_count_, 0);
  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());

  tab_helper->RemoveObserver(&observer);
}

// Tests that same-document navigations trigger classification.
TEST_F(ContextualCueingTabHelperTest,
       SameDocumentNavigationTriggersClassification) {
  web_state_->SetCurrentURL(GURL("https://example.com/page1"));
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  web::FakeNavigationContext nav_context;
  nav_context.SetUrl(GURL("https://example.com/page2"));
  nav_context.SetHasCommitted(true);
  nav_context.SetIsSameDocument(true);
  tab_helper->DidFinishNavigation(web_state_.get(), &nav_context);
}

// Tests that unsupported MIME types (like PDF) do not initiate classification
// or MES.
TEST_F(ContextualCueingTabHelperTest,
       UnsupportedMimeTypeDoesNotStartClassification) {
  const GURL test_url("https://example.com/document.pdf");
  web_state_->SetCurrentURL(test_url);
  web_state_->SetContentsMimeType("application/pdf");

  auto response = CreateTestCueResponse("Buy now", "Explore deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.call_count_, 0);

  tab_helper->RemoveObserver(&observer);
}

// Tests that background tabs provided by the delegate are attached to the MES
// request.
TEST_F(ContextualCueingTabHelperTest, BackgroundTabsCollectionFlow) {
  FakeContextualCueingDelegate delegate;
  delegate.SetBackgroundTabs({
      {GURL("https://example.com/bg1"), "Background Tab 1"},
      {GURL("https://example.com/bg2"), "Background Tab 2"},
  });

  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  auto response = CreateTestCueResponse("Buy now", "Explore deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->SetDelegate(&delegate);

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};

  OnPageClassified(tab_helper, test_url, categories);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  EXPECT_TRUE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.cue_call_count_, 1);

  tab_helper->RemoveObserver(&observer);
}

// Tests that historical tabs are not populated by default when
// `kMaxHistoricalTabs` is 0.
TEST_F(ContextualCueingTabHelperTest, HistoricalTabsDisabledByDefault) {
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  history::HistoryService* history_service =
      ios::HistoryServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(history_service);
  AddLocalVisit(history_service, GURL("https://example.com/history1"),
                u"History 1", base::Time::Now() - base::Minutes(5));

  auto response = CreateTestCueResponse("Buy now", "Explore deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};
  OnPageClassified(tab_helper, test_url, categories);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  ASSERT_TRUE(fake_opt_guide_service_->last_request().has_value());
  EXPECT_EQ(fake_opt_guide_service_->last_request()->historical_tabs_size(), 0);
}

// Tests that historical tabs are populated from `HistoryService` in
// reverse-chronological order, including search URLs, while excluding
// non-HTTP(S) URLs, visits from foreign devices, visits not known to sync,
// visits outside `kHistoricalTabsTimeWindow`, and deduplicating against the
// active tab, background tabs, and prior historical tabs via `GetWithoutRef()`.
TEST_F(ContextualCueingTabHelperTest, HistoricalTabsPopulatedAndDeduplicated) {
  base::test::ScopedFeatureList scoped_feature_list;
  InitFeatureListWithExtraParams(scoped_feature_list,
                                 {{kMaxHistoricalTabs.name, "10"}});

  FakeContextualCueingDelegate delegate;
  delegate.SetBackgroundTabs({
      {GURL("https://example.com/bg1"), "Background Tab 1"},
  });

  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  history::HistoryService* history_service =
      ios::HistoryServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(history_service);

  const base::Time now = base::Time::Now();
  // Active and background tab URLs (including with #ref) should be
  // deduplicated.
  AddLocalVisit(history_service,
                GURL("https://example.com/store/item123#reviews"),
                u"Active Tab With Ref", now - base::Minutes(1));
  AddLocalVisit(history_service, GURL("https://example.com/bg1#section"),
                u"Background Tab With Ref", now - base::Minutes(2));
  // Non-HTTP(S) URLs should be excluded.
  AddLocalVisit(history_service, GURL("file:///tmp/local.html"), u"Local File",
                now - base::Minutes(3));
  // Visits older than `kHistoricalTabsTimeWindow` (24h) should be excluded.
  AddLocalVisit(history_service, GURL("https://example.com/old_visit"),
                u"Old Visit", now - base::Hours(25));
  // Visits from a foreign device (non-empty `originator_cache_guid`) should be
  // excluded.
  class AddForeignVisitTask : public history::HistoryDBTask {
   public:
    explicit AddForeignVisitTask(base::Time visit_time)
        : visit_time_(visit_time) {}
    bool RunOnDBThread(history::HistoryBackend* backend,
                       history::HistoryDatabase* db) override {
      history::VisitRow foreign_visit;
      foreign_visit.visit_time = visit_time_;
      foreign_visit.transition = ui::PageTransitionFromInt(
          ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_CHAIN_START |
          ui::PAGE_TRANSITION_CHAIN_END);
      foreign_visit.originator_cache_guid = "foreign_device_guid";
      foreign_visit.is_known_to_sync = true;
      backend->AddSyncedVisit(GURL("https://example.com/foreign_visit"),
                              u"Foreign Visit", /*hidden=*/false, foreign_visit,
                              std::nullopt, std::nullopt);
      return true;
    }
    void DoneRunOnMainThread() override {}

   private:
    base::Time visit_time_;
  };
  history_service->ScheduleDBTask(
      FROM_HERE, std::make_unique<AddForeignVisitTask>(now - base::Minutes(4)),
      &history_task_tracker_);
  // Local visits not known to sync should be excluded.
  AddLocalVisit(history_service, GURL("https://example.com/unsynced_visit"),
                u"Unsynced Visit", now - base::Minutes(5),
                /*is_known_to_sync=*/false);

  // Eligible visits (including search URLs and #ref deduplication within
  // history).
  AddLocalVisit(history_service, GURL("https://example.com/history1"),
                u"History 1", now - base::Minutes(30));
  AddLocalVisit(history_service,
                GURL("https://www.google.com/search?q=test+query"),
                u"Google Search", now - base::Minutes(20));
  AddLocalVisit(history_service, GURL("https://example.com/history2#part1"),
                u"History 2 Old", now - base::Minutes(15));
  AddLocalVisit(history_service, GURL("https://example.com/history2#part2"),
                u"History 2 New", now - base::Minutes(10));

  auto response = CreateTestCueResponse("Buy now", "Explore deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->SetDelegate(&delegate);

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};
  OnPageClassified(tab_helper, test_url, categories);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  ASSERT_TRUE(fake_opt_guide_service_->last_request().has_value());
  const auto& request = *fake_opt_guide_service_->last_request();
  ASSERT_EQ(request.historical_tabs_size(), 3);

  EXPECT_EQ(request.historical_tabs(0).url(),
            "https://example.com/history2#part2");
  EXPECT_EQ(request.historical_tabs(0).title(), "History 2 New");
  EXPECT_FALSE(request.historical_tabs(0).has_tab_id());

  EXPECT_EQ(request.historical_tabs(1).url(),
            "https://www.google.com/search?q=test+query");
  EXPECT_EQ(request.historical_tabs(1).title(), "Google Search");
  EXPECT_FALSE(request.historical_tabs(1).has_tab_id());

  EXPECT_EQ(request.historical_tabs(2).url(), "https://example.com/history1");
  EXPECT_EQ(request.historical_tabs(2).title(), "History 1");
  EXPECT_FALSE(request.historical_tabs(2).has_tab_id());
}

// Tests that `historical_tabs` is capped at `kMaxHistoricalTabs`.
TEST_F(ContextualCueingTabHelperTest, MaxHistoricalTabsRespected) {
  base::test::ScopedFeatureList scoped_feature_list;
  InitFeatureListWithExtraParams(scoped_feature_list,
                                 {{kMaxHistoricalTabs.name, "5"}});

  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  history::HistoryService* history_service =
      ios::HistoryServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(history_service);

  const base::Time now = base::Time::Now();
  const size_t max_historical_tabs = kMaxHistoricalTabs.Get();
  const size_t total_visits = max_historical_tabs + 5;
  for (size_t i = 0; i < total_visits; ++i) {
    AddLocalVisit(
        history_service,
        GURL(base::StringPrintf("https://example.com/history/%zu", i)),
        base::UTF8ToUTF16(base::StringPrintf("History %zu", i)),
        now - base::Minutes(i + 1));
  }

  auto response = CreateTestCueResponse("Buy now", "Explore deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};
  OnPageClassified(tab_helper, test_url, categories);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  ASSERT_TRUE(fake_opt_guide_service_->last_request().has_value());
  EXPECT_EQ(
      static_cast<size_t>(
          fake_opt_guide_service_->last_request()->historical_tabs_size()),
      max_historical_tabs);
}

// Tests that error page navigations do not count towards page spacing.
TEST_F(ContextualCueingTabHelperTest, ErrorPageIgnoredForPageSpacing) {
  web_state_->SetCurrentURL(GURL("https://example.com/page1"));
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  web::FakeNavigationContext nav_context;
  nav_context.SetUrl(GURL("https://example.com/error"));
  nav_context.SetHasCommitted(true);
  nav_context.SetError([NSError errorWithDomain:NSURLErrorDomain
                                           code:NSURLErrorCannotConnectToHost
                                       userInfo:nil]);
  tab_helper->DidFinishNavigation(web_state_.get(), &nav_context);

  EXPECT_FALSE(tab_helper->GetCategories().has_value());
}

// Tests that responses without the expected Gemini in Chrome surface are
// rejected.
TEST_F(ContextualCueingTabHelperTest, MismatchedFulfillmentSurfaceRejected) {
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  // Response without gemini_in_chrome_surface.
  optimization_guide::proto::ContextualCueingResponse response;
  optimization_guide::proto::ContextualCue* cue =
      response.add_contextual_cues();
  cue->mutable_anchored_message_cue()->set_anchored_message_text("Buy now");
  cue->mutable_anchored_message_cue()->set_action_text("Explore deals");
  // Missing gemini_in_chrome_surface!

  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};

  OnPageClassified(tab_helper, test_url, categories);

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.cue_call_count_, 0);

  tab_helper->RemoveObserver(&observer);
}

// Tests that history sync off blocks classification.
TEST_F(ContextualCueingTabHelperTest, HistorySyncOffBlocksClassification) {
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  // Turn off history sync.
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  sync_service->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, syncer::UserSelectableTypeSet());

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  EXPECT_EQ(observer.call_count_, 0);

  tab_helper->RemoveObserver(&observer);
}

// Tests that ineligible users do not initiate classification.
TEST_F(ContextualCueingTabHelperTest, IneligibleUserBlocksClassification) {
  base::HistogramTester histogram_tester;
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  // Set user as ineligible in GeminiService.
  auto* gemini_service = static_cast<FakeGeminiService*>(
      GeminiServiceFactory::GetForProfile(profile_.get()));
  gemini_service->SetIsEligible(false);

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  EXPECT_EQ(observer.call_count_, 0);
  histogram_tester.ExpectBucketCount(kContextualCueingDecisionHistogram,
                                     ContextualCueingDecision::kUserIneligible,
                                     1);

  tab_helper->RemoveObserver(&observer);
}

// Tests that eligible profiles proceed past the Gemini eligibility gate.
TEST_F(ContextualCueingTabHelperTest, GeminiEligibilityAllowed) {
  base::HistogramTester histogram_tester;
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  auto* gemini_service = static_cast<FakeGeminiService*>(
      GeminiServiceFactory::GetForProfile(profile_.get()));
  gemini_service->SetIsEligible(true);

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  histogram_tester.ExpectBucketCount(kContextualCueingDecisionHistogram,
                                     ContextualCueingDecision::kUserIneligible,
                                     0);
}

// Tests that a signed-in user who has not accepted the Gemini consent is
// ineligible by default, since only the consented-users tier is enabled.
TEST_F(ContextualCueingTabHelperTest, UnconsentedUserBlockedByDefault) {
  base::HistogramTester histogram_tester;
  web_state_->SetCurrentURL(GURL("https://example.com/store/item123"));
  profile_->GetPrefs()->SetBoolean(prefs::kIOSBwgConsent, false);

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  EXPECT_FALSE(
      fake_page_classification_service_->last_classified_web_state_id_.valid());
  histogram_tester.ExpectBucketCount(kContextualCueingDecisionHistogram,
                                     ContextualCueingDecision::kUserIneligible,
                                     1);
}

// Tests that an unconsented signed-in user becomes eligible once the
// signed-in users tier is enabled.
TEST_F(ContextualCueingTabHelperTest, UnconsentedUserAllowedBySignedInTier) {
  base::test::ScopedFeatureList scoped_feature_list;
  InitFeatureListWithExtraParams(scoped_feature_list,
                                 {{kShowCuesToSignedInUsers.name, "true"}});
  base::HistogramTester histogram_tester;
  web_state_->SetCurrentURL(GURL("https://example.com/store/item123"));
  profile_->GetPrefs()->SetBoolean(prefs::kIOSBwgConsent, false);

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_EQ(fake_page_classification_service_->last_classified_web_state_id_,
            web_state_->GetUniqueIdentifier());
  histogram_tester.ExpectBucketCount(kContextualCueingDecisionHistogram,
                                     ContextualCueingDecision::kUserIneligible,
                                     0);
}

// Tests that signed-out users are ineligible by default.
TEST_F(ContextualCueingTabHelperTest, SignedOutUserBlockedByDefault) {
  base::HistogramTester histogram_tester;
  web_state_->SetCurrentURL(GURL("https://example.com/store/item123"));
  signin::ClearPrimaryAccount(
      IdentityManagerFactory::GetForProfile(profile_.get()));

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  EXPECT_FALSE(
      fake_page_classification_service_->last_classified_web_state_id_.valid());
  histogram_tester.ExpectBucketCount(kContextualCueingDecisionHistogram,
                                     ContextualCueingDecision::kUserIneligible,
                                     1);
}

// Tests that the all-users tier allows signed-out users and exempts them from
// the history sync requirement, which they cannot satisfy.
TEST_F(ContextualCueingTabHelperTest, SignedOutUserAllowedByAllUsersTier) {
  base::test::ScopedFeatureList scoped_feature_list;
  InitFeatureListWithExtraParams(scoped_feature_list,
                                 {{kShowCuesToAllUsers.name, "true"}});
  base::HistogramTester histogram_tester;
  web_state_->SetCurrentURL(GURL("https://example.com/store/item123"));
  signin::ClearPrimaryAccount(
      IdentityManagerFactory::GetForProfile(profile_.get()));
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  sync_service->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, syncer::UserSelectableTypeSet());

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_EQ(fake_page_classification_service_->last_classified_web_state_id_,
            web_state_->GetUniqueIdentifier());
  histogram_tester.ExpectBucketCount(kContextualCueingDecisionHistogram,
                                     ContextualCueingDecision::kUserIneligible,
                                     0);
  histogram_tester.ExpectBucketCount(kContextualCueingDecisionHistogram,
                                     ContextualCueingDecision::kHistorySyncOff,
                                     0);
}

// Tests that the all-users tier still honors the Gemini enterprise policy for
// signed-out users.
TEST_F(ContextualCueingTabHelperTest,
       SignedOutUserBlockedByPolicyInAllUsersTier) {
  base::test::ScopedFeatureList scoped_feature_list;
  InitFeatureListWithExtraParams(scoped_feature_list,
                                 {{kShowCuesToAllUsers.name, "true"}});
  base::HistogramTester histogram_tester;
  web_state_->SetCurrentURL(GURL("https://example.com/store/item123"));
  signin::ClearPrimaryAccount(
      IdentityManagerFactory::GetForProfile(profile_.get()));
  profile_->GetPrefs()->SetInteger(
      prefs::kGeminiEnabledByPolicy,
      static_cast<int>(gemini::SettingsPolicy::kNotAllowed));

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_FALSE(
      fake_page_classification_service_->last_classified_web_state_id_.valid());
  histogram_tester.ExpectBucketCount(kContextualCueingDecisionHistogram,
                                     ContextualCueingDecision::kUserIneligible,
                                     1);
}

// Tests that an otherwise eligible user is not shown cues when the
// `ChromeSuggestionsSettings` enterprise policy disables suggestions.
TEST_F(ContextualCueingTabHelperTest,
       ChromeSuggestionsPolicyDisabledBlocksClassification) {
  base::HistogramTester histogram_tester;
  web_state_->SetCurrentURL(GURL("https://example.com/store/item123"));
  profile_->GetPrefs()->SetInteger(
      optimization_guide::prefs::kChromeSuggestionsSettings,
      static_cast<int>(optimization_guide::prefs::
                           ChromeSuggestionsSettingsPolicyState::kDisabled));

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_FALSE(
      fake_page_classification_service_->last_classified_web_state_id_.valid());
  histogram_tester.ExpectUniqueSample(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kDisabledByEnterprisePolicy, 1);
}

// Tests that the `ChromeSuggestionsSettings` enterprise policy is still
// enforced when thresholds are ignored for testing.
TEST_F(ContextualCueingTabHelperTest,
       ChromeSuggestionsPolicyEnforcedWhenThresholdsIgnored) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kGeminiContextualSuggestionsCues,
        {{kGeminiContextualSuggestionsCuesIgnoreThresholdsParam, "true"}}}},
      {});
  base::HistogramTester histogram_tester;
  web_state_->SetCurrentURL(GURL("https://example.com/store/item123"));
  profile_->GetPrefs()->SetInteger(
      optimization_guide::prefs::kChromeSuggestionsSettings,
      static_cast<int>(optimization_guide::prefs::
                           ChromeSuggestionsSettingsPolicyState::kDisabled));

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  EXPECT_FALSE(
      fake_page_classification_service_->last_classified_web_state_id_.valid());
  histogram_tester.ExpectUniqueSample(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kDisabledByEnterprisePolicy, 1);
}

// Tests that disabling suggestions through the `ChromeSuggestionsSettings`
// enterprise policy while the browser is running cancels in-flight
// classification.
TEST_F(ContextualCueingTabHelperTest,
       ChromeSuggestionsPolicyDisabledCancelsClassification) {
  fake_page_classification_service_->set_auto_respond(false);
  web_state_->SetCurrentURL(GURL("https://example.com/store/item123"));

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);
  ASSERT_EQ(fake_page_classification_service_->last_classified_web_state_id_,
            web_state_->GetUniqueIdentifier());
  ASSERT_TRUE(
      fake_page_classification_service_->cancelled_web_state_ids_.empty());

  profile_->GetPrefs()->SetInteger(
      optimization_guide::prefs::kChromeSuggestionsSettings,
      static_cast<int>(optimization_guide::prefs::
                           ChromeSuggestionsSettingsPolicyState::kDisabled));

  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  ASSERT_EQ(fake_page_classification_service_->cancelled_web_state_ids_.size(),
            1u);
  EXPECT_EQ(fake_page_classification_service_->cancelled_web_state_ids_[0],
            web_state_->GetUniqueIdentifier());
}

// Tests that clearing the Gemini consent (e.g. on sign-out) cancels in-flight
// classification for a user who was only eligible through the consented tier.
TEST_F(ContextualCueingTabHelperTest, ConsentClearedCancelsClassification) {
  fake_page_classification_service_->set_auto_respond(false);
  web_state_->SetCurrentURL(GURL("https://example.com/store/item123"));

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);
  ASSERT_EQ(fake_page_classification_service_->last_classified_web_state_id_,
            web_state_->GetUniqueIdentifier());
  ASSERT_TRUE(
      fake_page_classification_service_->cancelled_web_state_ids_.empty());

  profile_->GetPrefs()->SetBoolean(prefs::kIOSBwgConsent, false);

  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  ASSERT_EQ(fake_page_classification_service_->cancelled_web_state_ids_.size(),
            1u);
  EXPECT_EQ(fake_page_classification_service_->cancelled_web_state_ids_[0],
            web_state_->GetUniqueIdentifier());
}

// Test that signing out cancels in-flight classification for an unconsented
// user in the signed-in users tier, even when `prefs::kIOSBwgConsent` does not
// change.
TEST_F(ContextualCueingTabHelperTest,
       SignOutCancelsClassificationInSignedInUsersTier) {
  base::test::ScopedFeatureList scoped_feature_list;
  InitFeatureListWithExtraParams(scoped_feature_list,
                                 {{kShowCuesToSignedInUsers.name, "true"}});
  profile_->GetPrefs()->ClearPref(prefs::kIOSBwgConsent);
  fake_page_classification_service_->set_auto_respond(false);
  web_state_->SetCurrentURL(GURL("https://example.com/store/item123"));

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);
  ASSERT_EQ(fake_page_classification_service_->last_classified_web_state_id_,
            web_state_->GetUniqueIdentifier());
  ASSERT_TRUE(
      fake_page_classification_service_->cancelled_web_state_ids_.empty());

  signin::ClearPrimaryAccount(
      IdentityManagerFactory::GetForProfile(profile_.get()));

  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  ASSERT_EQ(fake_page_classification_service_->cancelled_web_state_ids_.size(),
            1u);
  EXPECT_EQ(fake_page_classification_service_->cancelled_web_state_ids_[0],
            web_state_->GetUniqueIdentifier());
}

// Tests that when model execution is disabled by feature flag, MES is not
// called even if classification succeeds.
TEST_F(ContextualCueingTabHelperTest,
       ModelExecutionDisabledByFlagDoesNotCallMES) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kGeminiContextualSuggestionsCues,
        {{kGeminiContextualSuggestionsCuesOnDeviceClassifierParam, "true"},
         {kGeminiContextualSuggestionsCuesServerModelExecutionParam, "false"}}},
       {kPageActionMenu, {}}},
      {});

  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  auto response = CreateTestCueResponse("Buy now", "Explore deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};

  OnPageClassified(tab_helper, test_url, categories);

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.cue_call_count_, 0);

  tab_helper->RemoveObserver(&observer);
}

// Tests that when FET rejects triggering the cue at classification time,
// classification is skipped and decision kTargetFeatureNotEligible is recorded.
TEST_F(ContextualCueingTabHelperTest, FETBlocksStartClassification) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(*mock_tracker_,
              WouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillRepeatedly(testing::Return(false));

  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  histogram_tester.ExpectBucketCount(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kTargetFeatureNotEligible, 1);
  EXPECT_NE(fake_page_classification_service_->last_classified_web_state_id_,
            web_state_->GetUniqueIdentifier());
}

// Tests that when FET rejects triggering the cue when model execution response
// arrives, the cue is not propagated and kTargetFeatureNotEligible is recorded.
TEST_F(ContextualCueingTabHelperTest, FETBlocksModelExecutionResponse) {
  base::HistogramTester histogram_tester;

  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  auto response = CreateTestCueResponse("Buy now", "Explore deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  // Allow pre-check in OnPageClassified, but simulate FET blocking before
  // presenting the cue in OnModelExecutionResponseReceived.
  EXPECT_CALL(*mock_tracker_,
              WouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillOnce(
          testing::Return(true))  // EvaluatePageEligibility in OnPageClassified
      .WillRepeatedly(
          testing::Return(false));  // OnModelExecutionResponseReceived

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};

  OnPageClassified(tab_helper, test_url, categories);

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.cue_call_count_, 0);
  histogram_tester.ExpectBucketCount(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kTargetFeatureNotEligible, 1);

  tab_helper->RemoveObserver(&observer);
}

// Tests that hiding the tab dismisses active FET promo state.
TEST_F(ContextualCueingTabHelperTest, FETDismissedOnTabHideOrInvalidation) {
  web_state_->SetCurrentURL(GURL("https://example.com/store/item1"));
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  EXPECT_CALL(*mock_tracker_,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(tab_helper->BeginCuePresentation());

  EXPECT_CALL(*mock_tracker_,
              Dismissed(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .Times(1);
  tab_helper->WasHidden(web_state_.get());
}

// Tests that when FET rejects ShouldTriggerHelpUI during BeginCuePresentation,
// the decision kTargetFeatureNotEligible is recorded, CapTracker is not
// updated, and the cue is invalidated so callers stop showing the chip.
TEST_F(ContextualCueingTabHelperTest, BeginCuePresentationBlockedByFET) {
  base::HistogramTester histogram_tester;
  const GURL test_url("https://example.com/store/item1");
  web_state_->SetCurrentURL(test_url);

  auto response = CreateTestCueResponse("Buy now", "Explore deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  // Drive a real cue through the pipeline so there is something to invalidate.
  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};
  OnPageClassified(tab_helper, test_url, categories);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));
  ASSERT_EQ(observer.invalidated_call_count_, 0);

  EXPECT_CALL(*mock_tracker_,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillOnce(testing::Return(false));

  EXPECT_FALSE(tab_helper->BeginCuePresentation());

  // The cue is dropped and observers are told to tear down the chip.
  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.invalidated_call_count_, 1);

  histogram_tester.ExpectBucketCount(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kTargetFeatureNotEligible, 1);
  histogram_tester.ExpectBucketCount(kContextualCueingDecisionHistogram,
                                     ContextualCueingDecision::kSuccess, 0);

  auto* cap_service =
      ContextualCueingCapTrackerServiceFactory::GetForProfile(profile_.get());
  EXPECT_EQ(cap_service->CanShowNudge(test_url),
            ContextualCueingDecision::kSuccess);

  tab_helper->RemoveObserver(&observer);
}

// Tests that destroying the tab helper directly dismisses active FET promo.
TEST_F(ContextualCueingTabHelperTest, FETDismissedOnDestruction) {
  web_state_->SetCurrentURL(GURL("https://example.com/store/item1"));
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  EXPECT_CALL(*mock_tracker_,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillOnce(testing::Return(true));
  EXPECT_TRUE(tab_helper->BeginCuePresentation());

  EXPECT_CALL(*mock_tracker_,
              Dismissed(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .Times(1);
  web_state_->RemoveUserData(ContextualCueingTabHelper::UserDataKey());
}

// Tests that PageClassificationService detecting an eligible education page
// triggers Model Execution Service and delivers a contextual cue.
TEST_F(ContextualCueingTabHelperTest,
       TestPageClassificationService_EducationEligible) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kPageClassification,
        {{kPageClassificationModeParam, "verticals_only"}}},
       {kGeminiContextualSuggestionsCues,
        {{kGeminiContextualSuggestionsCuesServerModelExecutionParam, "true"},
         {kEducationClassifierThreshold.name, "0.5"}}},
       {kPageActionMenu, {}}},
      {});

  const GURL test_url("https://example.edu/course");
  web_state_->SetCurrentURL(test_url);

  auto response = CreateTestCueResponse("Summarize lecture", "Explore notes");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  PageClassificationResult result{
      .category_results = {CategoryResult{
          .category_type = page_content_annotations::CategoryType::kEducation,
          .score = 0.90f,
          .is_eligible = true,
      }},
  };
  fake_page_classification_vertical_service_->SetCannedResult(result);

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  ASSERT_TRUE(tab_helper->GetPageClassificationResult().has_value());
  EXPECT_TRUE(tab_helper->GetPageClassificationResult()->IsEligibleForCategory(
      page_content_annotations::CategoryType::kEducation));
  ASSERT_TRUE(tab_helper->GetCategories().has_value());
  EXPECT_EQ(tab_helper->GetCategories()->size(), 1u);
  EXPECT_EQ((*tab_helper->GetCategories())[0].category_type,
            page_content_annotations::CategoryType::kEducation);

  EXPECT_EQ(tab_helper->GetContextualCue()
                ->anchored_message_cue()
                .anchored_message_text(),
            "Summarize lecture");
  EXPECT_EQ(
      tab_helper->GetContextualCue()->anchored_message_cue().action_text(),
      "Explore notes");
  EXPECT_EQ(observer.cue_call_count_, 1);

  tab_helper->RemoveObserver(&observer);
}

// Tests that PageClassificationService detecting an eligible shopping page
// triggers Model Execution Service and delivers a contextual cue.
TEST_F(ContextualCueingTabHelperTest,
       TestPageClassificationService_ShoppingEligible) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kPageClassification,
        {{kPageClassificationModeParam, "verticals_only"}}},
       {kGeminiContextualSuggestionsCues,
        {{kGeminiContextualSuggestionsCuesServerModelExecutionParam, "true"}}},
       {kPageActionMenu, {}}},
      {});

  const GURL test_url("https://example.com/products/shoes");
  web_state_->SetCurrentURL(test_url);

  auto response = CreateTestCueResponse("Price drop alert", "View discounts");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  PageClassificationResult result{
      .category_results = {CategoryResult{
          .category_type = page_content_annotations::CategoryType::kShopping,
          .score = 0.85f,
          .is_eligible = true,
      }},
  };
  fake_page_classification_vertical_service_->SetCannedResult(result);

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  ASSERT_TRUE(tab_helper->GetPageClassificationResult().has_value());
  EXPECT_TRUE(tab_helper->GetPageClassificationResult()->IsEligibleForCategory(
      page_content_annotations::CategoryType::kShopping));
  ASSERT_TRUE(tab_helper->GetCategories().has_value());
  EXPECT_EQ(tab_helper->GetCategories()->size(), 1u);
  EXPECT_EQ((*tab_helper->GetCategories())[0].category_type,
            page_content_annotations::CategoryType::kShopping);

  EXPECT_EQ(observer.cue_call_count_, 1);

  tab_helper->RemoveObserver(&observer);
}

// Tests that cancelling classification notifies PageClassificationService.
TEST_F(ContextualCueingTabHelperTest,
       TestPageClassificationService_Cancellation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kPageClassification,
        {{kPageClassificationModeParam, "verticals_only"}}},
       {kPageActionMenu, {}}},
      {});

  fake_page_classification_vertical_service_->set_auto_respond(false);

  const GURL test_url("https://example.com/course");
  web_state_->SetCurrentURL(test_url);

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_EQ(
      fake_page_classification_vertical_service_->last_classified_web_state_id_,
      web_state_->GetUniqueIdentifier());

  tab_helper->WasHidden(web_state_.get());

  EXPECT_EQ(fake_page_classification_vertical_service_->cancelled_web_state_ids_
                .size(),
            1u);
  EXPECT_EQ(
      fake_page_classification_vertical_service_->cancelled_web_state_ids_[0],
      web_state_->GetUniqueIdentifier());
}

// Tests that when classification mode is kOnDeviceWithVerticalsFallback and the
// on-device model returns std::nullopt (e.g. model unavailable/error), the tab
// helper falls back sequentially to PageClassificationService.
TEST_F(ContextualCueingTabHelperTest,
       TestFallback_ModelUnavailable_FallsBackToVerticals) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kGeminiContextualSuggestionsCues,
        {{kGeminiContextualSuggestionsCuesServerModelExecutionParam, "true"},
         {kEducationClassifierThreshold.name, "0.5"}}},
       {kPageClassification,
        {{kPageClassificationModeParam, "on_device_with_fallback"}}},
       {kPageActionMenu, {}}},
      {});

  const GURL test_url("https://example.com/course/math");
  web_state_->SetCurrentURL(test_url);

  // On-device classifier returns nullopt (unavailable / failure).
  fake_page_classification_service_->SetCannedCategories(std::nullopt);

  // Fallback service returns eligible Education result.
  PageClassificationResult fallback_result{
      .category_results = {CategoryResult{
          .category_type = page_content_annotations::CategoryType::kEducation,
          .score = 0.80f,
          .is_eligible = true,
      }},
  };
  fake_page_classification_vertical_service_->SetCannedResult(fallback_result);

  auto response = CreateTestCueResponse("Study Guide", "Explore Concepts");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  EXPECT_EQ(fake_page_classification_service_->last_classified_web_state_id_,
            web_state_->GetUniqueIdentifier());
  EXPECT_EQ(
      fake_page_classification_vertical_service_->last_classified_web_state_id_,
      web_state_->GetUniqueIdentifier());

  ASSERT_TRUE(tab_helper->GetCategories().has_value());
  EXPECT_EQ(tab_helper->GetCategories()->size(), 1u);
  EXPECT_EQ((*tab_helper->GetCategories())[0].category_type,
            page_content_annotations::CategoryType::kEducation);
  EXPECT_EQ(observer.cue_call_count_, 1);

  tab_helper->RemoveObserver(&observer);
}

// Tests that when classification mode is kVerticalsOnly, the on-device model is
// skipped and PageClassificationService is used directly.
TEST_F(ContextualCueingTabHelperTest, TestMode_VerticalsOnly) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kGeminiContextualSuggestionsCues,
        {{kGeminiContextualSuggestionsCuesServerModelExecutionParam, "true"},
         {kEducationClassifierThreshold.name, "0.5"}}},
       {kPageClassification,
        {{kPageClassificationModeParam, "verticals_only"}}},
       {kPageActionMenu, {}}},
      {});

  const GURL test_url("https://example.com/course/physics");
  web_state_->SetCurrentURL(test_url);

  PageClassificationResult result{
      .category_results = {CategoryResult{
          .category_type = page_content_annotations::CategoryType::kEducation,
          .score = 0.85f,
          .is_eligible = true,
      }},
  };
  fake_page_classification_vertical_service_->SetCannedResult(result);

  auto response = CreateTestCueResponse("Physics Notes", "Review Formulas");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  // On-device service was NOT called.
  EXPECT_FALSE(
      fake_page_classification_service_->last_classified_web_state_id_.valid());
  // Fallback / vertical service was called.
  EXPECT_EQ(
      fake_page_classification_vertical_service_->last_classified_web_state_id_,
      web_state_->GetUniqueIdentifier());

  EXPECT_TRUE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(tab_helper->GetActiveCategoryType(),
            page_content_annotations::CategoryType::kEducation);
  EXPECT_EQ(tab_helper->GetContextualCueUiType(),
            ContextualCueUiType::kMessage);
  EXPECT_EQ(observer.cue_call_count_, 1);

  // Dismissing the cue switches Education to Omnibox Chip UI permanently.
  EXPECT_TRUE(tab_helper->BeginCuePresentation());
  tab_helper->RecordCueDismissed();
  EXPECT_EQ(
      ContextualCueingCapTrackerServiceFactory::GetForProfile(profile_.get())
          ->GetCueUiTypeForCategory(
              page_content_annotations::CategoryType::kEducation),
      ContextualCueUiType::kOmniboxChip);
  // Shopping vertical remains on Message UI.
  EXPECT_EQ(
      ContextualCueingCapTrackerServiceFactory::GetForProfile(profile_.get())
          ->GetCueUiTypeForCategory(
              page_content_annotations::CategoryType::kShopping),
      ContextualCueUiType::kMessage);

  tab_helper->RemoveObserver(&observer);
}

// Tests that enabling kGeminiContextualSuggestionsCuesIgnoreThresholdsParam
// forces on-device classification (even when kPageClassification is set to
// verticals_only), bypasses FET and CapTracker limits, and always returns
// Message UI.
TEST_F(ContextualCueingTabHelperTest,
       IgnoreContextualCueingThresholdsForcesOnDeviceAndMessageUi) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kGeminiContextualSuggestionsCues,
        {{kGeminiContextualSuggestionsCuesIgnoreThresholdsParam, "true"}}},
       {kPageClassification,
        {{kPageClassificationModeParam, "verticals_only"}}},
       {kPageActionMenu, {}}},
      {});

  // Verify that core eligibility gates (Gemini eligibility and History Sync)
  // are also bypassed when thresholds are ignored.
  auto* gemini_service = static_cast<FakeGeminiService*>(
      GeminiServiceFactory::GetForProfile(profile_.get()));
  gemini_service->SetIsEligible(false);
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  sync_service->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, syncer::UserSelectableTypeSet());

  // Verify that FET methods are completely bypassed and never invoked.
  EXPECT_CALL(*mock_tracker_,
              WouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .Times(0);
  EXPECT_CALL(*mock_tracker_,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .Times(0);

  const GURL test_url("https://example.com/shop/shoes");
  web_state_->SetCurrentURL(test_url);

  std::vector<page_content_annotations::Category> categories = {
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.55f},
  };
  fake_page_classification_service_->SetCannedCategories(categories);

  auto response = CreateTestCueResponse("Compare Prices", "Find Deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  // On-device classification service WAS forced despite verticals_only config.
  EXPECT_EQ(fake_page_classification_service_->last_classified_web_state_id_,
            web_state_->GetUniqueIdentifier());

  // Cue was received with Message UI and BeginCuePresentation succeeds despite
  // FET returning false.
  EXPECT_EQ(tab_helper->GetContextualCueUiType(),
            ContextualCueUiType::kMessage);
  EXPECT_TRUE(tab_helper->BeginCuePresentation());
  tab_helper->RecordCueDismissed();

  // After dismissal in default UI mode, the vertical transitions to
  // Omnibox Chip UI.
  EXPECT_EQ(
      ContextualCueingCapTrackerServiceFactory::GetForProfile(profile_.get())
          ->GetCueUiTypeForCategory(
              page_content_annotations::CategoryType::kShopping),
      ContextualCueUiType::kOmniboxChip);
}

// Test that model execution uses `ModelExecutionServiceType::kPrivateAi` by
// default when `kUsePrivateAi` is not overridden.
TEST_F(ContextualCueingTabHelperTest, ModelExecutionUsesPrivateAiByDefault) {
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  auto response = CreateTestCueResponse("Buy now", "Explore deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};
  OnPageClassified(tab_helper, test_url, categories);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  ASSERT_TRUE(fake_opt_guide_service_->last_service_type().has_value());
  EXPECT_EQ(fake_opt_guide_service_->last_service_type().value(),
            optimization_guide::ModelExecutionServiceType::kPrivateAi);
}

// Test that model execution uses `ModelExecutionServiceType::kDefault` when
// `kUsePrivateAi` is set to false.
TEST_F(ContextualCueingTabHelperTest,
       ModelExecutionUsesDefaultWhenPrivateAiDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kGeminiContextualSuggestionsCues,
        {{kGeminiContextualSuggestionsCuesOnDeviceClassifierParam, "true"},
         {kGeminiContextualSuggestionsCuesServerModelExecutionParam, "true"},
         {kUsePrivateAi.name, "false"}}},
       {kPageActionMenu, {}}},
      {});

  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  auto response = CreateTestCueResponse("Buy now", "Explore deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};
  OnPageClassified(tab_helper, test_url, categories);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  ASSERT_TRUE(fake_opt_guide_service_->last_service_type().has_value());
  EXPECT_EQ(fake_opt_guide_service_->last_service_type().value(),
            optimization_guide::ModelExecutionServiceType::kDefault);
}

// Tests that when Gemini suggestions setting is disabled, classification is
// blocked, cap tracking does not record page navigation, and no decision
// metric is logged.
TEST_F(ContextualCueingTabHelperTest,
       TestSuggestionsSettingDisabledBlocksClassification) {
  base::HistogramTester histogram_tester;
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  profile_->GetPrefs()->SetBoolean(prefs::kIOSGeminiSuggestionsSetting, false);

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  EXPECT_FALSE(
      fake_page_classification_service_->last_classified_web_state_id_.valid());
  EXPECT_EQ(observer.call_count_, 0);
  histogram_tester.ExpectTotalCount(kContextualCueingDecisionHistogram, 0);

  tab_helper->RemoveObserver(&observer);
}

// Tests that if the Gemini suggestions setting is disabled while
// classification is in-flight, kUserOptedOut is recorded when results arrive.
TEST_F(ContextualCueingTabHelperTest,
       TestSuggestionsSettingDisabledDuringClassificationRecordsUserOptedOut) {
  base::HistogramTester histogram_tester;
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  fake_page_classification_service_->set_auto_respond(false);

  // Disable feature flag during TabHelper creation so the pref observer is not
  // registered, simulating an in-flight race where the callback arrives after
  // the setting is disabled.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({}, {kGeminiContextualSuggestionsCues});

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  // Steal pending callback to simulate an in-flight classification response.
  auto callback =
      std::move(fake_page_classification_service_->pending_callback_);

  // User disables suggestions setting while classification was running.
  profile_->GetPrefs()->SetBoolean(prefs::kIOSGeminiSuggestionsSetting, false);

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};
  std::move(callback).Run(categories);

  histogram_tester.ExpectBucketCount(kContextualCueingDecisionHistogram,
                                     ContextualCueingDecision::kUserOptedOut,
                                     1);
}

// Tests that if the user becomes ineligible for Gemini while classification
// is in-flight, kUserIneligible is recorded when results arrive.
TEST_F(ContextualCueingTabHelperTest,
       TestUserIneligibleDuringClassificationRecordsUserIneligible) {
  base::HistogramTester histogram_tester;
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  fake_page_classification_service_->set_auto_respond(false);

  auto* gemini_service = static_cast<FakeGeminiService*>(
      GeminiServiceFactory::GetForProfile(profile_.get()));
  gemini_service->SetIsEligible(true);

  // Disable feature flag during TabHelper creation so the service observer is
  // not registered, simulating an in-flight race where the callback arrives
  // after eligibility is revoked.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({}, {kGeminiContextualSuggestionsCues});

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  // Steal pending callback to simulate an in-flight classification response.
  auto callback =
      std::move(fake_page_classification_service_->pending_callback_);

  // User becomes ineligible (e.g. enterprise policy change).
  gemini_service->SetIsEligible(false);

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};
  std::move(callback).Run(categories);

  histogram_tester.ExpectBucketCount(kContextualCueingDecisionHistogram,
                                     ContextualCueingDecision::kUserIneligible,
                                     1);
}

// Tests that disabling the Gemini suggestions setting while a cue is active
// invalidates the cue and notifies observers.
TEST_F(ContextualCueingTabHelperTest,
       TestSuggestionsSettingDisabledDismissesActiveCue) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kGeminiContextualSuggestionsCues,
        {{kGeminiContextualSuggestionsCuesServerModelExecutionParam, "true"}}},
       {kPageActionMenu, {}}},
      {});

  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  fake_page_classification_service_->SetCannedCategories(
      std::vector<page_content_annotations::Category>{
          {page_content_annotations::CategoryType::kShopping, 0.85f}});

  auto response = CreateTestCueResponse("Buy Boots", "Shop Deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));
  EXPECT_EQ(observer.cue_call_count_, 1);
  EXPECT_EQ(observer.invalidated_call_count_, 0);

  // Toggle suggestions setting to false.
  profile_->GetPrefs()->SetBoolean(prefs::kIOSGeminiSuggestionsSetting, false);

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  EXPECT_EQ(observer.invalidated_call_count_, 1);

  tab_helper->RemoveObserver(&observer);
}

// Tests that re-enabling Gemini suggestions setting does not restart
// classification until the next navigation.
TEST_F(ContextualCueingTabHelperTest,
       TestSuggestionsSettingReEnabledWaitsForNextNavigation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kGeminiContextualSuggestionsCues,
        {{kGeminiContextualSuggestionsCuesServerModelExecutionParam, "true"}}},
       {kPageActionMenu, {}}},
      {});

  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);
  web_state_->WasShown();

  fake_page_classification_service_->SetCannedCategories(
      std::vector<page_content_annotations::Category>{
          {page_content_annotations::CategoryType::kShopping, 0.85f}});

  auto response = CreateTestCueResponse("Buy Boots", "Shop Deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  // Disable setting before creating tab helper and loading page.
  profile_->GetPrefs()->SetBoolean(prefs::kIOSGeminiSuggestionsSetting, false);

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.cue_call_count_, 0);

  // Re-enable setting.
  profile_->GetPrefs()->SetBoolean(prefs::kIOSGeminiSuggestionsSetting, true);

  // Does not restart classification immediately.
  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.cue_call_count_, 0);

  // Next navigation starts classification.
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));
  EXPECT_EQ(observer.cue_call_count_, 1);

  tab_helper->RemoveObserver(&observer);
}

// Tests that changing Gemini eligibility dynamically (e.g. enterprise policy)
// invalidates an active cue and re-enabling it allows classification on next
// navigation.
TEST_F(ContextualCueingTabHelperTest,
       TestGeminiEligibilityDynamicChangeTogglesCue) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kGeminiContextualSuggestionsCues,
        {{kGeminiContextualSuggestionsCuesServerModelExecutionParam, "true"}}},
       {kPageActionMenu, {}}},
      {});

  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);
  web_state_->WasShown();

  fake_page_classification_service_->SetCannedCategories(
      std::vector<page_content_annotations::Category>{
          {page_content_annotations::CategoryType::kShopping, 0.85f}});

  auto response = CreateTestCueResponse("Buy Boots", "Shop Deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  auto* gemini_service = static_cast<FakeGeminiService*>(
      GeminiServiceFactory::GetForProfile(profile_.get()));
  gemini_service->SetIsEligible(true);

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));
  EXPECT_EQ(observer.cue_call_count_, 1);
  EXPECT_EQ(observer.invalidated_call_count_, 0);

  // Dynamically disable eligibility (e.g., enterprise policy applied).
  gemini_service->SetIsEligible(false);

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  EXPECT_EQ(observer.invalidated_call_count_, 1);

  // Dynamically re-enable eligibility.
  gemini_service->SetIsEligible(true);

  // Does not restart classification immediately.
  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.cue_call_count_, 1);

  // Next navigation starts classification.
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));
  EXPECT_EQ(observer.cue_call_count_, 2);

  tab_helper->RemoveObserver(&observer);
}

// Tests that ShowContextualCueChip successfully configures and shows the badge
// on LocationBarBadgeCommands.
TEST_F(ContextualCueingTabHelperTest, TestShowContextualCueChip_Success) {
  const GURL test_url("https://example.com/article");
  web_state_->SetCurrentURL(test_url);

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  optimization_guide::proto::ContextualCue cue;
  cue.mutable_gemini_in_chrome_surface()->set_prompt("Summarize this article");
  auto* message_cue = cue.mutable_anchored_message_cue();
  message_cue->set_anchored_message_text("Anchored message");
  message_cue->set_action_text("Summarize");

  NotifyContextualCueReceived(tab_helper, cue);
  ASSERT_TRUE(tab_helper->GetContextualCue().has_value());

  id mock_badge_handler = OCMProtocolMock(@protocol(LocationBarBadgeCommands));
  OCMExpect([mock_badge_handler
      updateBadgeConfig:[OCMArg checkWithBlock:^BOOL(
                                    LocationBarBadgeConfiguration* config) {
        return config.badgeType ==
                   LocationBarBadgeType::kGeminiServerContextualCueChip &&
               [config.badgeText isEqualToString:@"Summarize"] &&
               !config.shouldHideBadgeAfterChipCollapse;
      }]]);

  EXPECT_TRUE(tab_helper->ShowContextualCueChip(mock_badge_handler));
  EXPECT_NSEQ(tab_helper->GetContextualCuePrompt(), @"Summarize this article");
  EXPECT_OCMOCK_VERIFY(mock_badge_handler);
}

// Tests that `ShowContextualCueChip()` fails and does not show the badge if the
// Feature Engagement Tracker rejects the cue.
TEST_F(ContextualCueingTabHelperTest,
       TestShowContextualCueChip_RejectedByFeatureEngagement) {
  web_state_->SetCurrentURL(GURL("https://example.com/article"));

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  optimization_guide::proto::ContextualCue cue;
  cue.mutable_gemini_in_chrome_surface()->set_prompt("Summarize this article");
  cue.mutable_anchored_message_cue()->set_action_text("Summarize");
  NotifyContextualCueReceived(tab_helper, cue);
  ASSERT_TRUE(tab_helper->GetContextualCue().has_value());

  EXPECT_CALL(*mock_tracker_,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillOnce(testing::Return(false));
  id mock_badge_handler =
      OCMStrictProtocolMock(@protocol(LocationBarBadgeCommands));
  OCMReject([mock_badge_handler updateBadgeConfig:[OCMArg any]]);

  EXPECT_FALSE(tab_helper->ShowContextualCueChip(mock_badge_handler));

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_OCMOCK_VERIFY(mock_badge_handler);
}

// Tests that ShowContextualCueChip fails and does not show badge if no cue is
// available.
TEST_F(ContextualCueingTabHelperTest, TestShowContextualCueChip_NoCue) {
  const GURL test_url("https://example.com/article");
  web_state_->SetCurrentURL(test_url);

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  ASSERT_FALSE(tab_helper->GetContextualCue().has_value());

  id mock_badge_handler = OCMProtocolMock(@protocol(LocationBarBadgeCommands));
  [[mock_badge_handler reject] updateBadgeConfig:[OCMArg any]];

  EXPECT_FALSE(tab_helper->ShowContextualCueChip(mock_badge_handler));
  EXPECT_EQ(tab_helper->GetContextualCuePrompt(), nil);
  EXPECT_OCMOCK_VERIFY(mock_badge_handler);
}

// Tests that a model execution response arriving after Gemini (Helios) was
// invoked is dropped rather than stored as a cue that can never be shown.
TEST_F(ContextualCueingTabHelperTest,
       TestModelExecutionResponseDroppedWhenGeminiInvoked) {
  base::HistogramTester histogram_tester;
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  // Gemini is invoked after the request was issued but before its response.
  tab_helper->SetGeminiInvoked(true);
  OnModelExecutionResponseReceived(
      tab_helper, test_url, CreateTestCueResponse("Buy now", "Explore deals"));

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.cue_call_count_, 1);
  EXPECT_FALSE(observer.notified_cue_.has_value());
  // The cue was never stored, so there was nothing to invalidate.
  EXPECT_EQ(observer.invalidated_call_count_, 0);
  histogram_tester.ExpectBucketCount(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kSidePanelShowing, 1);

  tab_helper->RemoveObserver(&observer);
}

// Tests that a cue already stored is dropped at presentation time while Gemini
// (Helios) is invoked in the window hosting the tab.
TEST_F(ContextualCueingTabHelperTest, TestCueNotPresentedWhenGeminiInvoked) {
  base::HistogramTester histogram_tester;
  web_state_->SetCurrentURL(GURL("https://example.com/article"));
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->SetGeminiInvoked(true);
  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  optimization_guide::proto::ContextualCue cue;
  cue.mutable_gemini_in_chrome_surface()->set_prompt("Summarize this article");
  NotifyContextualCueReceived(tab_helper, cue);

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(observer.invalidated_call_count_, 1);
  histogram_tester.ExpectBucketCount(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kSidePanelShowing, 1);

  tab_helper->RemoveObserver(&observer);
}

// Tests that no model execution request is issued while Gemini (Helios) is
// invoked in the window hosting the tab.
TEST_F(ContextualCueingTabHelperTest,
       TestModelExecutionSkippedWhenGeminiInvoked) {
  base::HistogramTester histogram_tester;
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing,
      CreateTestCueResponse("Buy now", "Explore deals"),
      "optimization_guide.proto.ContextualCueingResponse");
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->SetGeminiInvoked(true);

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};
  fake_page_classification_service_->SetCannedCategories(categories);
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);
  // `categories_` is set at the start of `ProcessClassificationResult()` and
  // the Gemini gate runs synchronously within that same call.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetCategories().has_value(); }));

  EXPECT_FALSE(fake_opt_guide_service_->last_service_type().has_value());
  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  histogram_tester.ExpectBucketCount(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kSidePanelShowing, 1);
}

// Tests that a cue is requested again once Gemini (Helios) has been dismissed
// after having been invoked.
TEST_F(ContextualCueingTabHelperTest,
       TestModelExecutionProceedsAfterGeminiDismissed) {
  base::HistogramTester histogram_tester;
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing,
      CreateTestCueResponse("Buy now", "Explore deals"),
      "optimization_guide.proto.ContextualCueingResponse");
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->SetGeminiInvoked(true);
  tab_helper->SetGeminiInvoked(false);
  EXPECT_FALSE(tab_helper->is_gemini_invoked());

  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};
  fake_page_classification_service_->SetCannedCategories(categories);
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  EXPECT_TRUE(fake_opt_guide_service_->last_service_type().has_value());
  histogram_tester.ExpectBucketCount(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kSidePanelShowing, 0);
}

// Tests that a cue already on screen is dismissed once Gemini (Helios) is
// invoked in the hosting window, and that the dismissal is deferred so the
// invoking call stack (e.g. tapping the cue) completes first.
TEST_F(ContextualCueingTabHelperTest,
       TestPresentedCueDismissedWhenGeminiInvoked) {
  web_state_->SetCurrentURL(GURL("https://example.com/article"));
  web_state_->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  InfoBarManagerImpl::CreateForWebState(web_state_.get());
  infobars::InfoBarManager* infobar_manager =
      InfoBarManagerImpl::FromWebState(web_state_.get());

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  NotifyContextualCueReceived(tab_helper, CreatePresentableCue());
  ASSERT_EQ(infobar_manager->infobars().size(), 1u);

  tab_helper->SetGeminiInvoked(true);
  EXPECT_TRUE(tab_helper->is_gemini_invoked());
  EXPECT_TRUE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(infobar_manager->infobars().size(), 1u);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return observer.invalidated_call_count_ == 1; }));
  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(infobar_manager->infobars().size(), 0u);

  tab_helper->RemoveObserver(&observer);
}

// Tests that Gemini (Helios) being dismissed does not affect a cue on screen.
TEST_F(ContextualCueingTabHelperTest, TestPresentedCueKeptWhenGeminiDismissed) {
  web_state_->SetCurrentURL(GURL("https://example.com/article"));
  web_state_->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  InfoBarManagerImpl::CreateForWebState(web_state_.get());

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  NotifyContextualCueReceived(tab_helper, CreatePresentableCue());
  ASSERT_TRUE(tab_helper->GetContextualCue().has_value());

  tab_helper->SetGeminiInvoked(false);
  // Flush the task queue so any task the update might have posted would have
  // run before asserting that nothing changed.
  base::test::TestFuture<void> flushed;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flushed.GetCallback());
  ASSERT_TRUE(flushed.Wait());

  EXPECT_TRUE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(
      InfoBarManagerImpl::FromWebState(web_state_.get())->infobars().size(),
      1u);
}

// Tests that repeated `SetGeminiInvoked(true)` calls only dismiss the cue once
// and do not re-notify observers.
TEST_F(ContextualCueingTabHelperTest, TestSetGeminiInvokedIsIdempotent) {
  web_state_->SetCurrentURL(GURL("https://example.com/article"));
  web_state_->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  InfoBarManagerImpl::CreateForWebState(web_state_.get());

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);
  NotifyContextualCueReceived(tab_helper, CreatePresentableCue());
  ASSERT_TRUE(tab_helper->GetContextualCue().has_value());

  tab_helper->SetGeminiInvoked(true);
  tab_helper->SetGeminiInvoked(true);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return observer.invalidated_call_count_ >= 1; }));
  base::test::TestFuture<void> flushed;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flushed.GetCallback());
  ASSERT_TRUE(flushed.Wait());

  EXPECT_EQ(observer.invalidated_call_count_, 1);
  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());

  tab_helper->RemoveObserver(&observer);
}

namespace {

using private_insights::events::ContextualCueLogEvent;

// Page that the cue is shown on in the Private Insights logging tests.
constexpr char kCuePageUrl[] = "https://example.com/store/item1";
constexpr char16_t kCuePageTitle[] = u"Item 1";
constexpr char kCuePageTitleUtf8[] = "Item 1";

// Background tabs that the delegate offers in the `recent_pages` tests.
constexpr char kBackgroundTabUrl1[] = "https://example.com/bg1";
constexpr char kBackgroundTabTitle1[] = "Background Tab 1";
constexpr char kBackgroundTabUrl2[] = "https://example.com/bg2";
constexpr char kBackgroundTabTitle2[] = "Background Tab 2";

// Keys of the page objects that `recent_pages` lists as JSON.
constexpr char kRecentPageTitleKey[] = "title";
constexpr char kRecentPageUrlKey[] = "url";

// Records the events that the tab helper logs, instead of queuing them for
// upload.
class MockPrivateInsightsService
    : public private_insights::PrivateInsightsService {
 public:
  MockPrivateInsightsService(
      PrefService* local_state,
      const base::FilePath& profile_dir,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory)
      : private_insights::PrivateInsightsService(
            local_state,
            profile_dir,
            std::move(url_loader_factory)) {}
  MOCK_METHOD(void,
              LogContextualCueEvent,
              (ContextualCueLogEvent event),
              (override));
};

// Builds a `MockPrivateInsightsService`. It is never `Init()`-ed, so it never
// uploads and needs no URL loader factory.
std::unique_ptr<KeyedService> BuildMockPrivateInsightsService(
    ProfileIOS& profile) {
  return std::make_unique<testing::NiceMock<MockPrivateInsightsService>>(
      GetApplicationContext()->GetLocalState(), profile.GetStatePath(),
      /*url_loader_factory=*/nullptr);
}

// Returns `CreateCuesFeatureParams()` with `kEnablePrivateInsightsLogging` set
// to `logging_enabled`.
base::FieldTrialParams CreateCuesFeatureParamsWithLogging(
    bool logging_enabled) {
  base::FieldTrialParams params = CreateCuesFeatureParams();
  params[kEnablePrivateInsightsLogging.name] =
      logging_enabled ? "true" : "false";
  return params;
}

// Matches a `ContextualCueLogEvent` of `event_type` that has a `cue_id`.
testing::Matcher<ContextualCueLogEvent> IsCueEvent(
    ContextualCueLogEvent::EventType event_type) {
  return testing::AllOf(
      testing::Property(&ContextualCueLogEvent::event_type, event_type),
      testing::Property(&ContextualCueLogEvent::cue_id,
                        testing::Not(testing::IsEmpty())));
}

// Returns the `recent_pages` entry of the page at `url` titled `title`.
base::DictValue CreateRecentPage(std::string_view url, std::string_view title) {
  return base::DictValue()
      .Set(kRecentPageTitleKey, title)
      .Set(kRecentPageUrlKey, url);
}

}  // namespace

// Fixture for the Private Insights logging of `ContextualCueingTabHelper`. It
// enables logging, injects a `MockPrivateInsightsService`, and creates the tab
// helper on `kCuePageUrl`.
class ContextualCueingTabHelperPrivateInsightsTest
    : public ContextualCueingTabHelperTest {
 protected:
  ContextualCueingTabHelperPrivateInsightsTest()
      : ContextualCueingTabHelperTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ContextualCueingTabHelperTest::SetUp();
    logging_feature_list_.InitWithFeaturesAndParameters(
        {{kGeminiContextualSuggestionsCues,
          CreateCuesFeatureParamsWithLogging(/*logging_enabled=*/true)},
         {kIOSPrivateInsightsService, {}}},
        {});
    ASSERT_TRUE(IsPrivateInsightsLoggingEnabled());

    mock_service_ = static_cast<MockPrivateInsightsService*>(
        PrivateInsightsServiceFactory::GetForProfile(*profile_));
    ASSERT_TRUE(mock_service_);

    web_state_->SetCurrentURL(GURL(kCuePageUrl));
    web_state_->SetTitle(kCuePageTitle);
    ContextualCueingTabHelper::CreateForWebState(web_state_.get());
    tab_helper_ = ContextualCueingTabHelper::FromWebState(web_state_.get());
  }

  void TearDown() override {
    tab_helper_ = nullptr;
    mock_service_ = nullptr;
    ContextualCueingTabHelperTest::TearDown();
  }

  void AddTestingFactories(TestProfileIOS::Builder& builder) override {
    builder.AddTestingFactory(PrivateInsightsServiceFactory::GetInstance(),
                              base::BindOnce(&BuildMockPrivateInsightsService));
  }

  // Simulates a committed navigation of `web_state_` to `url`.
  void SimulateNavigation(const GURL& url, bool is_same_document) {
    web_state_->SetCurrentURL(url);
    web::FakeNavigationContext navigation_context;
    navigation_context.SetUrl(url);
    navigation_context.SetHasCommitted(true);
    navigation_context.SetIsSameDocument(is_same_document);
    web_state_->OnNavigationFinished(&navigation_context);
  }

  // Delivers a cue for `kCuePageUrl` through classification and server model
  // execution, with the background tabs of `delegate_` sent in the request.
  void ReceiveCueFromServer() {
    tab_helper_->SetDelegate(&delegate_);
    fake_opt_guide_service_->SetResponse(
        optimization_guide::ModelBasedCapabilityKey::kContextualCueing,
        CreateTestCueResponse("Buy now", "Explore deals"),
        "optimization_guide.proto.ContextualCueingResponse");
    std::vector<page_content_annotations::Category> categories = {
        {page_content_annotations::CategoryType::kShopping, 0.85f}};
    OnPageClassified(tab_helper_, GURL(kCuePageUrl), categories);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return tab_helper_->GetContextualCue().has_value(); }));
  }

  // Expects exactly one SHOWN and then one `interaction_type` event to be
  // logged, saving them in `shown_event` and `interaction_event`.
  void ExpectShownThen(ContextualCueLogEvent::EventType interaction_type,
                       ContextualCueLogEvent* shown_event,
                       ContextualCueLogEvent* interaction_event) {
    testing::InSequence sequence;
    EXPECT_CALL(*mock_service_,
                LogContextualCueEvent(IsCueEvent(ContextualCueLogEvent::SHOWN)))
        .WillOnce(testing::SaveArg<0>(shown_event));
    EXPECT_CALL(*mock_service_,
                LogContextualCueEvent(IsCueEvent(interaction_type)))
        .WillOnce(testing::SaveArg<0>(interaction_event));
  }

  // Expects exactly one SHOWN and then one CLICKED to be logged, and saves them
  // in `shown_event` and `clicked_event`.
  void ExpectShownThenClicked(ContextualCueLogEvent* shown_event,
                              ContextualCueLogEvent* clicked_event) {
    ExpectShownThen(ContextualCueLogEvent::CLICKED, shown_event, clicked_event);
  }

  // Expects exactly one SHOWN and then one DISMISSED to be logged, and saves
  // them in `shown_event` and `dismissed_event`.
  void ExpectShownThenDismissed(ContextualCueLogEvent* shown_event,
                                ContextualCueLogEvent* dismissed_event) {
    ExpectShownThen(ContextualCueLogEvent::DISMISSED, shown_event,
                    dismissed_event);
  }

  // Expects SHOWN to be logged once and no other event, so that any interaction
  // event fails the test.
  void ExpectOnlyShown() {
    EXPECT_CALL(*mock_service_, LogContextualCueEvent(
                                    IsCueEvent(ContextualCueLogEvent::SHOWN)));
  }

  // `PrivateInsightsService` CHECKs that local state exists.
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  base::test::ScopedFeatureList logging_feature_list_;
  // Outlives `tab_helper_`, which `TearDown()` destroys with `web_state_`.
  FakeContextualCueingDelegate delegate_;
  raw_ptr<MockPrivateInsightsService> mock_service_ = nullptr;
  raw_ptr<ContextualCueingTabHelper> tab_helper_ = nullptr;
};

// Tests that CLICKED is built from the snapshot taken when the cue was shown:
// it carries the `cue_id`, page and cue texts of SHOWN even though the cue was
// invalidated and the page changed in between.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       ClickAfterInvalidationLogsShownSnapshot) {
  const optimization_guide::proto::ContextualCue cue = CreatePresentableCue();
  tab_helper_->SetContextualCueForTesting(cue);
  ContextualCueLogEvent shown_event;
  ContextualCueLogEvent clicked_event;
  ExpectShownThenClicked(&shown_event, &clicked_event);

  ASSERT_TRUE(tab_helper_->BeginCuePresentation());
  // Invoking Gemini invalidates the cue in a posted task.
  tab_helper_->SetGeminiInvoked(true);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !tab_helper_->GetContextualCue().has_value(); }));
  // Changes the live page without a navigation event, which would end the
  // presentation, so that CLICKED can only get the page from the snapshot.
  web_state_->SetCurrentURL(GURL("https://example.com/store/item2"));
  web_state_->SetTitle(u"Item 2");
  tab_helper_->RecordCueClicked();

  EXPECT_EQ(clicked_event.cue_id(), shown_event.cue_id());
  for (const ContextualCueLogEvent* event : {&shown_event, &clicked_event}) {
    EXPECT_EQ(event->cue_context().active_page().url(), kCuePageUrl);
    EXPECT_EQ(event->cue_context().active_page().title(), kCuePageTitleUtf8);
    EXPECT_EQ(event->cue_details().suggestion_text(),
              cue.anchored_message_cue().anchored_message_text());
    EXPECT_EQ(event->cue_details().button_text(),
              cue.anchored_message_cue().action_text());
    EXPECT_EQ(event->cue_details().prompt(),
              cue.gemini_in_chrome_surface().prompt());
  }
}

// Tests that each presentation gets a fresh `cue_id`, and that dismissal and
// click events carry the `cue_id` of their own presentation.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest, EachShowHasFreshCueId) {
  tab_helper_->SetContextualCueForTesting(CreatePresentableCue());

  std::vector<ContextualCueLogEvent> events;
  EXPECT_CALL(*mock_service_, LogContextualCueEvent)
      .Times(4)
      .WillRepeatedly([&events](ContextualCueLogEvent event) {
        events.push_back(std::move(event));
      });

  ASSERT_TRUE(tab_helper_->BeginCuePresentation());
  tab_helper_->RecordCueDismissed();
  ASSERT_TRUE(tab_helper_->BeginCuePresentation());
  tab_helper_->RecordCueClicked();

  ASSERT_THAT(events,
              testing::ElementsAre(IsCueEvent(ContextualCueLogEvent::SHOWN),
                                   IsCueEvent(ContextualCueLogEvent::DISMISSED),
                                   IsCueEvent(ContextualCueLogEvent::SHOWN),
                                   IsCueEvent(ContextualCueLogEvent::CLICKED)));
  EXPECT_EQ(events[1].cue_id(), events[0].cue_id());
  EXPECT_NE(events[0].cue_id(), events[2].cue_id());
  EXPECT_EQ(events[3].cue_id(), events[2].cue_id());
}

// Tests that a presentation logs at most one CLICKED with elapsed
// `shown_duration_ms`, and that a subsequent dismissal logs nothing.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest, SecondClickLogsNothing) {
  tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
  ContextualCueLogEvent shown_event;
  ContextualCueLogEvent clicked_event;
  ExpectShownThenClicked(&shown_event, &clicked_event);

  ASSERT_TRUE(tab_helper_->BeginCuePresentation());
  task_environment_.FastForwardBy(base::Milliseconds(1500));
  tab_helper_->RecordCueClicked();
  tab_helper_->RecordCueClicked();
  tab_helper_->RecordCueDismissed();

  EXPECT_EQ(shown_event.shown_duration_ms(), 0);
  EXPECT_EQ(clicked_event.cue_id(), shown_event.cue_id());
  EXPECT_EQ(clicked_event.shown_duration_ms(), 1500);
}

// Tests that an explicit user dismissal logs DISMISSED once with the same
// `cue_id` as SHOWN and elapsed `shown_duration_ms`, and ends the presentation
// so that a repeated dismissal or later click logs nothing.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest, DismissLogsDismissed) {
  tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
  ContextualCueLogEvent shown_event;
  ContextualCueLogEvent dismissed_event;
  ExpectShownThenDismissed(&shown_event, &dismissed_event);

  ASSERT_TRUE(tab_helper_->BeginCuePresentation());
  task_environment_.FastForwardBy(base::Milliseconds(2300));
  tab_helper_->RecordCueDismissed();
  tab_helper_->RecordCueDismissed();
  tab_helper_->RecordCueClicked();

  EXPECT_EQ(shown_event.shown_duration_ms(), 0);
  EXPECT_EQ(dismissed_event.cue_id(), shown_event.cue_id());
  EXPECT_EQ(dismissed_event.shown_duration_ms(), 2300);
}

// Tests that a passive timeout does not log DISMISSED and ends the presentation
// so that a later dismissal or click logs nothing.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       TimeoutDoesNotLogDismissed) {
  tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
  ExpectOnlyShown();

  ASSERT_TRUE(tab_helper_->BeginCuePresentation());
  task_environment_.FastForwardBy(base::Seconds(5));
  tab_helper_->RecordCueTimedOut();
  tab_helper_->RecordCueDismissed();
  tab_helper_->RecordCueClicked();
}

// Tests that programmatic teardown (hiding the tab or invoking Gemini) does not
// log DISMISSED even if the UI notifies `RecordCueDismissed()` afterwards.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       ProgrammaticInvalidationDoesNotLogDismissed) {
  // Tab hidden before UI teardown triggers `RecordCueDismissed()`.
  {
    tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
    ExpectOnlyShown();
    ASSERT_TRUE(tab_helper_->BeginCuePresentation());
    web_state_->WasHidden();
    ASSERT_FALSE(tab_helper_->GetContextualCue().has_value());
    tab_helper_->RecordCueDismissed();
    testing::Mock::VerifyAndClearExpectations(mock_service_);
  }

  // Gemini invoked before UI teardown triggers `RecordCueDismissed()`.
  {
    web_state_->WasShown();
    tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
    ExpectOnlyShown();
    ASSERT_TRUE(tab_helper_->BeginCuePresentation());
    tab_helper_->SetGeminiInvoked(true);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !tab_helper_->GetContextualCue().has_value(); }));
    tab_helper_->RecordCueDismissed();
  }
}

// Tests that a show rejected by the Feature Engagement Tracker still ends the
// previous presentation, so that a later click is not logged for it.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       RejectedShowEndsPreviousPresentation) {
  tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
  ExpectOnlyShown();
  ASSERT_TRUE(tab_helper_->BeginCuePresentation());
  // Hiding the tab drops the cue and ends the Feature Engagement Tracker
  // session, but keeps the presentation.
  web_state_->WasHidden();

  ON_CALL(*mock_tracker_,
          ShouldTriggerHelpUI(
              testing::Ref(feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillByDefault(testing::Return(false));
  tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
  ASSERT_FALSE(tab_helper_->BeginCuePresentation());
  tab_helper_->RecordCueClicked();
}

// Tests that a navigation to a new page ends the presentation, as it tears the
// cue down, so that a later click logs nothing.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       ClickAfterNavigationLogsNothing) {
  tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
  ExpectOnlyShown();

  ASSERT_TRUE(tab_helper_->BeginCuePresentation());
  SimulateNavigation(GURL("https://example.com/store/item2"),
                     /*is_same_document=*/false);
  tab_helper_->RecordCueClicked();
}

// Tests that a fragment navigation keeps the presentation, as it does not
// invalidate the cue either, so that a later click logs CLICKED.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       ClickAfterFragmentNavigationLogsClicked) {
  tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
  ContextualCueLogEvent shown_event;
  ContextualCueLogEvent clicked_event;
  ExpectShownThenClicked(&shown_event, &clicked_event);

  ASSERT_TRUE(tab_helper_->BeginCuePresentation());
  SimulateNavigation(GURL(std::string(kCuePageUrl) + "#reviews"),
                     /*is_same_document=*/true);
  ASSERT_TRUE(tab_helper_->GetContextualCue().has_value());
  tab_helper_->RecordCueClicked();

  EXPECT_EQ(clicked_event.cue_id(), shown_event.cue_id());
}

// Tests that hiding the tab keeps the presentation, so that a click recorded
// after Gemini hid the tab (e.g. if presented full screen) is still logged.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       ClickAfterTabHiddenLogsClicked) {
  tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
  ContextualCueLogEvent shown_event;
  ContextualCueLogEvent clicked_event;
  ExpectShownThenClicked(&shown_event, &clicked_event);

  ASSERT_TRUE(tab_helper_->BeginCuePresentation());
  web_state_->WasHidden();
  ASSERT_FALSE(tab_helper_->GetContextualCue().has_value());
  tab_helper_->RecordCueClicked();

  EXPECT_EQ(clicked_event.cue_id(), shown_event.cue_id());
}

// Tests that opting out of Gemini suggestions ends the presentation, as it
// tears the cue down, so that a later click logs nothing.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       ClickAfterOptOutLogsNothing) {
  tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
  ExpectOnlyShown();

  ASSERT_TRUE(tab_helper_->BeginCuePresentation());
  profile_->GetPrefs()->SetBoolean(prefs::kIOSGeminiSuggestionsSetting, false);
  tab_helper_->RecordCueClicked();
}

// Tests that nothing is logged while `kEnablePrivateInsightsLogging` is off,
// even with contextual cues enabled.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       NoEventsWhenLoggingDisabled) {
  base::test::ScopedFeatureList disable_logging;
  disable_logging.InitAndEnableFeatureWithParameters(
      kGeminiContextualSuggestionsCues,
      CreateCuesFeatureParamsWithLogging(/*logging_enabled=*/false));
  ASSERT_TRUE(IsGeminiContextualSuggestionsCuesEnabled());
  ASSERT_FALSE(IsPrivateInsightsLoggingEnabled());
  tab_helper_->SetContextualCueForTesting(CreatePresentableCue());

  EXPECT_CALL(*mock_service_, LogContextualCueEvent).Times(0);
  ASSERT_TRUE(tab_helper_->BeginCuePresentation());
  tab_helper_->RecordCueClicked();
}

// Tests that nothing is logged when the Feature Engagement Tracker rejects the
// cue, which is then never shown.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       NoEventsWhenFeatureEngagementTrackerRejects) {
  ON_CALL(*mock_tracker_,
          ShouldTriggerHelpUI(
              testing::Ref(feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillByDefault(testing::Return(false));
  tab_helper_->SetContextualCueForTesting(CreatePresentableCue());

  EXPECT_CALL(*mock_service_, LogContextualCueEvent).Times(0);
  EXPECT_FALSE(tab_helper_->BeginCuePresentation());
  tab_helper_->RecordCueClicked();
}

// Tests that nothing is logged, and nothing crashes, for an off-the-record
// profile, which never has a `PrivateInsightsService`.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       NoEventsForOffTheRecordProfile) {
  ProfileIOS* otr_profile = profile_->GetOffTheRecordProfile();
  ASSERT_TRUE(otr_profile);
  ASSERT_EQ(PrivateInsightsServiceFactory::GetForProfile(*otr_profile),
            nullptr);
  auto otr_web_state = std::make_unique<web::FakeWebState>();
  otr_web_state->SetBrowserState(otr_profile);
  otr_web_state->SetCurrentURL(GURL(kCuePageUrl));
  ContextualCueingTabHelper::CreateForWebState(otr_web_state.get());
  ContextualCueingTabHelper* otr_tab_helper =
      ContextualCueingTabHelper::FromWebState(otr_web_state.get());
  otr_tab_helper->SetContextualCueForTesting(CreatePresentableCue());

  EXPECT_CALL(*mock_service_, LogContextualCueEvent).Times(0);
  ASSERT_TRUE(otr_tab_helper->BeginCuePresentation());
  otr_tab_helper->RecordCueClicked();
}

// Tests that nothing is logged for a presentation without a cue.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest, NoEventsWithoutCue) {
  ASSERT_FALSE(tab_helper_->GetContextualCue().has_value());

  EXPECT_CALL(*mock_service_, LogContextualCueEvent).Times(0);
  EXPECT_TRUE(tab_helper_->BeginCuePresentation());
  tab_helper_->RecordCueClicked();
}

// Tests that SHOWN lists, as `recent_pages`, the delegate's background tabs
// that were sent with the request that produced the cue.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       RecentPagesListBackgroundTabsSentWithRequest) {
  delegate_.SetBackgroundTabs({
      {GURL(kBackgroundTabUrl1), kBackgroundTabTitle1},
      // Not sent, as it duplicates the active page.
      {GURL(kCuePageUrl), kCuePageTitleUtf8},
      {GURL(kBackgroundTabUrl2), kBackgroundTabTitle2},
  });
  ASSERT_NO_FATAL_FAILURE(ReceiveCueFromServer());

  ContextualCueLogEvent shown_event;
  EXPECT_CALL(*mock_service_,
              LogContextualCueEvent(IsCueEvent(ContextualCueLogEvent::SHOWN)))
      .WillOnce(testing::SaveArg<0>(&shown_event));
  ASSERT_TRUE(tab_helper_->BeginCuePresentation());

  EXPECT_THAT(
      shown_event.cue_context().recent_pages(),
      base::test::IsJson(base::ListValue()
                             .Append(CreateRecentPage(kBackgroundTabUrl1,
                                                      kBackgroundTabTitle1))
                             .Append(CreateRecentPage(kBackgroundTabUrl2,
                                                      kBackgroundTabTitle2))));
}

// Tests that background tabs are only logged for the cue that their request
// produced, and are not kept for a later cue.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       RecentPagesNotReusedForLaterCue) {
  delegate_.SetBackgroundTabs(
      {{GURL(kBackgroundTabUrl1), kBackgroundTabTitle1}});
  ContextualCueLogEvent shown_event;
  EXPECT_CALL(*mock_service_,
              LogContextualCueEvent(IsCueEvent(ContextualCueLogEvent::SHOWN)))
      .Times(2)
      .WillRepeatedly(testing::SaveArg<0>(&shown_event));

  ASSERT_NO_FATAL_FAILURE(ReceiveCueFromServer());
  ASSERT_TRUE(tab_helper_->BeginCuePresentation());
  ASSERT_THAT(shown_event.cue_context().recent_pages(),
              base::test::IsJson(base::ListValue().Append(
                  CreateRecentPage(kBackgroundTabUrl1, kBackgroundTabTitle1))));

  // Hiding the tab invalidates the cue and ends the Feature Engagement Tracker
  // session, so that another cue can be shown.
  web_state_->WasHidden();
  tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
  ASSERT_TRUE(tab_helper_->BeginCuePresentation());

  EXPECT_THAT(shown_event.cue_context().recent_pages(),
              base::test::IsJson(base::ListValue()));
}

// Tests that the infobar logs SHOWN when it is presented and CLICKED when its
// button is tapped.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       InfobarLogsShownAndClicked) {
  web_state_->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  InfoBarManagerImpl::CreateForWebState(web_state_.get());
  infobars::InfoBarManager* infobar_manager =
      InfoBarManagerImpl::FromWebState(web_state_.get());
  ContextualCueLogEvent shown_event;
  ContextualCueLogEvent clicked_event;
  ExpectShownThenClicked(&shown_event, &clicked_event);

  NotifyContextualCueReceived(tab_helper_, CreatePresentableCue());
  ASSERT_EQ(infobar_manager->infobars().size(), 1u);
  ConfirmInfoBarDelegate* infobar_delegate =
      infobar_manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(infobar_delegate);
  infobar_delegate->Accept();

  EXPECT_EQ(clicked_event.cue_id(), shown_event.cue_id());
}

// Tests that dismissing an infobar banner by user gesture logs DISMISSED once
// with elapsed `shown_duration_ms`, whereas passive timeout (`InfoBarDismissed`
// without `OnBannerDismissedByUser`) logs only SHOWN.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       InfobarDismissLogsDismissedAndTimeoutLogsNothing) {
  web_state_->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  InfoBarManagerImpl::CreateForWebState(web_state_.get());
  infobars::InfoBarManager* infobar_manager =
      InfoBarManagerImpl::FromWebState(web_state_.get());

  // Explicit user dismissal via banner swipe.
  {
    ContextualCueLogEvent shown_event;
    ContextualCueLogEvent dismissed_event;
    ExpectShownThenDismissed(&shown_event, &dismissed_event);

    NotifyContextualCueReceived(tab_helper_, CreatePresentableCue());
    ASSERT_EQ(infobar_manager->infobars().size(), 1u);
    auto* infobar_delegate = static_cast<ContextualCueInfobarDelegate*>(
        infobar_manager->infobars()[0]->delegate());
    ASSERT_TRUE(infobar_delegate);
    task_environment_.FastForwardBy(base::Milliseconds(1800));
    infobar_delegate->OnBannerDismissedByUser();
    infobar_delegate->InfoBarDismissed();
    infobar_manager->RemoveAllInfoBars(/*animate=*/false);

    EXPECT_EQ(shown_event.shown_duration_ms(), 0);
    EXPECT_EQ(dismissed_event.cue_id(), shown_event.cue_id());
    EXPECT_EQ(dismissed_event.shown_duration_ms(), 1800);
    testing::Mock::VerifyAndClearExpectations(mock_service_);
  }

  // Passive timeout (banner disappears without user dismissal).
  {
    ExpectOnlyShown();

    NotifyContextualCueReceived(tab_helper_, CreatePresentableCue());
    ASSERT_EQ(infobar_manager->infobars().size(), 1u);
    auto* infobar_delegate = static_cast<ContextualCueInfobarDelegate*>(
        infobar_manager->infobars()[0]->delegate());
    ASSERT_TRUE(infobar_delegate);
    task_environment_.FastForwardBy(base::Seconds(5));
    infobar_delegate->InfoBarDismissed();
    infobar_manager->RemoveAllInfoBars(/*animate=*/false);
  }
}

// Tests that settings-sheet actions (EDIT_PROMPT, CLICKED_SETTINGS, DISMISSED)
// log once with the originating presentation's `cue_id` and elapsed
// `shown_duration_ms`, and that repeated or later interactions log nothing.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       SettingsSheetInteractionsLogOnceWithOriginalCueIdAndDuration) {
  // Edit prompt from settings sheet.
  {
    tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
    ContextualCueLogEvent shown_event;
    ContextualCueLogEvent edit_event;
    ExpectShownThen(ContextualCueLogEvent::EDIT_PROMPT, &shown_event,
                    &edit_event);

    ASSERT_TRUE(tab_helper_->BeginCuePresentation());
    tab_helper_->RecordCueSettingsSheetOpened();
    task_environment_.FastForwardBy(base::Milliseconds(1700));
    tab_helper_->RecordCueEditPrompt();
    // Subsequent actions on the same presentation must log nothing.
    tab_helper_->RecordCueSuggestionsSettings();
    tab_helper_->RecordCueSettingsSheetDismissed();
    tab_helper_->RecordCueClicked();

    EXPECT_EQ(shown_event.shown_duration_ms(), 0);
    EXPECT_EQ(edit_event.cue_id(), shown_event.cue_id());
    EXPECT_EQ(edit_event.shown_duration_ms(), 1700);
    testing::Mock::VerifyAndClearExpectations(mock_service_);
  }

  // Manage suggestions from settings sheet.
  {
    tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
    ContextualCueLogEvent shown_event;
    ContextualCueLogEvent settings_event;
    ExpectShownThen(ContextualCueLogEvent::CLICKED_SETTINGS, &shown_event,
                    &settings_event);

    ASSERT_TRUE(tab_helper_->BeginCuePresentation());
    tab_helper_->RecordCueSettingsSheetOpened();
    task_environment_.FastForwardBy(base::Milliseconds(2100));
    tab_helper_->RecordCueSuggestionsSettings();
    tab_helper_->RecordCueSettingsSheetDismissed();

    EXPECT_EQ(settings_event.cue_id(), shown_event.cue_id());
    EXPECT_EQ(settings_event.shown_duration_ms(), 2100);
    testing::Mock::VerifyAndClearExpectations(mock_service_);
  }

  // Dismissing the settings sheet logs DISMISSED.
  {
    tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
    ContextualCueLogEvent shown_event;
    ContextualCueLogEvent dismissed_event;
    ExpectShownThenDismissed(&shown_event, &dismissed_event);

    ASSERT_TRUE(tab_helper_->BeginCuePresentation());
    tab_helper_->RecordCueSettingsSheetOpened();
    task_environment_.FastForwardBy(base::Milliseconds(2600));
    tab_helper_->RecordCueSettingsSheetDismissed();
    tab_helper_->RecordCueEditPrompt();

    EXPECT_EQ(dismissed_event.cue_id(), shown_event.cue_id());
    EXPECT_EQ(dismissed_event.shown_duration_ms(), 2600);
    testing::Mock::VerifyAndClearExpectations(mock_service_);
  }
}

// Tests that resetting settings-sheet state, navigating to a new page, or
// opting out drops the settings-sheet Private Insights snapshot so later
// settings-sheet callbacks log nothing.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest,
       SettingsSheetResetNavigationAndOptOutDropSnapshot) {
  // Explicit reset.
  {
    tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
    ExpectOnlyShown();
    ASSERT_TRUE(tab_helper_->BeginCuePresentation());
    tab_helper_->RecordCueSettingsSheetOpened();
    tab_helper_->ResetCueSettingsSheetState();
    tab_helper_->RecordCueSettingsSheetDismissed();
    testing::Mock::VerifyAndClearExpectations(mock_service_);
  }

  // Navigation to a new page.
  {
    tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
    ExpectOnlyShown();
    ASSERT_TRUE(tab_helper_->BeginCuePresentation());
    tab_helper_->RecordCueSettingsSheetOpened();
    SimulateNavigation(GURL("https://example.com/store/item2"),
                       /*is_same_document=*/false);
    tab_helper_->RecordCueEditPrompt();
    testing::Mock::VerifyAndClearExpectations(mock_service_);
  }

  // Opting out of Gemini suggestions.
  {
    tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
    ExpectOnlyShown();
    ASSERT_TRUE(tab_helper_->BeginCuePresentation());
    tab_helper_->RecordCueSettingsSheetOpened();
    profile_->GetPrefs()->SetBoolean(prefs::kIOSGeminiSuggestionsSetting,
                                     false);
    tab_helper_->RecordCueSuggestionsSettings();
  }
}

// Tests that the omnibox chip logs SHOWN when it is shown and CLICKED when it
// is tapped.
TEST_F(ContextualCueingTabHelperPrivateInsightsTest, ChipLogsShownAndClicked) {
  tab_helper_->SetContextualCueForTesting(CreatePresentableCue());
  ContextualCueLogEvent shown_event;
  ContextualCueLogEvent clicked_event;
  ExpectShownThenClicked(&shown_event, &clicked_event);

  ASSERT_TRUE(tab_helper_->ShowContextualCueChip(
      OCMProtocolMock(@protocol(LocationBarBadgeCommands))));
  // Like `LocationBarBadgeMediator`, a tap starts Gemini before recording the
  // click.
  tab_helper_->SetGeminiInvoked(true);
  tab_helper_->RecordCueClicked();

  EXPECT_EQ(clicked_event.cue_id(), shown_event.cue_id());
}

namespace {

// Builds a `TestProfileIOS` with lazy classification service factories (without
// eagerly calling `GetForProfile()`) and a Gemini-eligible signed-in user.
std::unique_ptr<TestProfileIOS> BuildLazyClassifierTestProfile(
    bool consented,
    bool history_sync_enabled) {
  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(GeminiServiceFactory::GetInstance(),
                            base::BindOnce(&BuildFakeGeminiService));
  builder.AddTestingFactory(
      InProcessCategoryClassificationServiceFactory::GetInstance(),
      base::BindOnce(&BuildTestInProcessClassificationService));
  builder.AddTestingFactory(
      OnDevicePageClassificationServiceFactory::GetInstance(),
      base::BindOnce(&BuildTestPageClassificationService));
  builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                            base::BindOnce(&CreateTestSyncService));
  builder.AddTestingFactory(
      IdentityManagerFactory::GetInstance(),
      base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                         BuildIdentityManagerForTests));
  std::unique_ptr<TestProfileIOS> profile = std::move(builder).Build();

  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile.get()));
  sync_service->GetUserSettings()->SetSelectedTypes(
      history_sync_enabled, history_sync_enabled
                                ? syncer::UserSelectableTypeSet::All()
                                : syncer::UserSelectableTypeSet());

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile.get());
  AccountInfo account_info = signin::MakePrimaryAccountAvailable(
      identity_manager, "user@gmail.com", signin::ConsentLevel::kSignin);
  AccountCapabilitiesTestMutator mutator(&account_info);
  mutator.set_can_use_model_execution_features(true);
  mutator.set_can_use_gemini_in_chrome(true);
  signin::UpdateAccountInfoForAccount(identity_manager, account_info);
  profile->GetPrefs()->SetBoolean(prefs::kIOSBwgConsent, consented);
  return profile;
}

}  // namespace

// Tests that `ContextualCueingTabHelper` immediately warms up
// `InProcessCategoryClassificationService` on creation when the user is
// eligible and consented, even on an ineligible URL like `chrome://newtab/`,
// without instantiating `OnDevicePageClassificationService`.
TEST_F(ContextualCueingTabHelperTest,
       WarmsUpOnDeviceClassifierOnCreationWhenEligible) {
  std::unique_ptr<TestProfileIOS> profile = BuildLazyClassifierTestProfile(
      /*consented=*/true, /*history_sync_enabled=*/true);
  ASSERT_FALSE(
      InProcessCategoryClassificationServiceFactory::GetForProfileIfExists(
          profile.get()));

  web::FakeWebState web_state;
  web_state.SetBrowserState(profile.get());
  web_state.SetCurrentURL(GURL("chrome://newtab/"));
  ContextualCueingTabHelper::CreateForWebState(&web_state);

  EXPECT_TRUE(
      InProcessCategoryClassificationServiceFactory::GetForProfileIfExists(
          profile.get()));
  EXPECT_FALSE(OnDevicePageClassificationServiceFactory::GetForProfileIfExists(
      profile.get()));
}

// Tests that `InProcessCategoryClassificationService` is not warmed up on
// creation when the `ChromeSuggestionsSettings` enterprise policy disables
// suggestions, even for an otherwise eligible user.
TEST_F(ContextualCueingTabHelperTest,
       DoesNotWarmUpOnDeviceClassifierWhenChromeSuggestionsDisabledByPolicy) {
  std::unique_ptr<TestProfileIOS> profile = BuildLazyClassifierTestProfile(
      /*consented=*/true, /*history_sync_enabled=*/true);
  profile->GetPrefs()->SetInteger(
      optimization_guide::prefs::kChromeSuggestionsSettings,
      static_cast<int>(optimization_guide::prefs::
                           ChromeSuggestionsSettingsPolicyState::kDisabled));

  web::FakeWebState web_state;
  web_state.SetBrowserState(profile.get());
  web_state.SetCurrentURL(GURL("chrome://newtab/"));
  ContextualCueingTabHelper::CreateForWebState(&web_state);

  EXPECT_FALSE(
      InProcessCategoryClassificationServiceFactory::GetForProfileIfExists(
          profile.get()));
}

// Tests that `InProcessCategoryClassificationService` warms up when the
// `ChromeSuggestionsSettings` enterprise policy is changed back to enabled
// while the browser is running.
TEST_F(ContextualCueingTabHelperTest,
       WarmsUpOnDeviceClassifierWhenChromeSuggestionsReenabledByPolicy) {
  std::unique_ptr<TestProfileIOS> profile = BuildLazyClassifierTestProfile(
      /*consented=*/true, /*history_sync_enabled=*/true);
  profile->GetPrefs()->SetInteger(
      optimization_guide::prefs::kChromeSuggestionsSettings,
      static_cast<int>(optimization_guide::prefs::
                           ChromeSuggestionsSettingsPolicyState::kDisabled));

  web::FakeWebState web_state;
  web_state.SetBrowserState(profile.get());
  web_state.SetCurrentURL(GURL("chrome://newtab/"));
  ContextualCueingTabHelper::CreateForWebState(&web_state);
  ASSERT_FALSE(
      InProcessCategoryClassificationServiceFactory::GetForProfileIfExists(
          profile.get()));

  profile->GetPrefs()->SetInteger(
      optimization_guide::prefs::kChromeSuggestionsSettings,
      static_cast<int>(optimization_guide::prefs::
                           ChromeSuggestionsSettingsPolicyState::kEnabled));

  EXPECT_TRUE(
      InProcessCategoryClassificationServiceFactory::GetForProfileIfExists(
          profile.get()));
}

// Tests that `InProcessCategoryClassificationService` is not instantiated for
// unconsented users, and warms up immediately when the user grants Helios
// consent (`prefs::kIOSBwgConsent`) and enables History Sync.
TEST_F(ContextualCueingTabHelperTest,
       WarmsUpOnDeviceClassifierUponHeliosConsentAndHistorySync) {
  std::unique_ptr<TestProfileIOS> profile = BuildLazyClassifierTestProfile(
      /*consented=*/false, /*history_sync_enabled=*/false);
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile.get());
  web_state.SetCurrentURL(GURL("chrome://newtab/"));
  ContextualCueingTabHelper::CreateForWebState(&web_state);

  EXPECT_FALSE(
      InProcessCategoryClassificationServiceFactory::GetForProfileIfExists(
          profile.get()));

  // Helios FRE accepted while History Sync is still off: still not created.
  profile->GetPrefs()->SetBoolean(prefs::kIOSBwgConsent, true);
  EXPECT_FALSE(
      InProcessCategoryClassificationServiceFactory::GetForProfileIfExists(
          profile.get()));

  // Enabling History Sync immediately warms up model registration.
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile.get()));
  sync_service->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/true, syncer::UserSelectableTypeSet::All());
  sync_service->FireStateChanged();
  EXPECT_TRUE(
      InProcessCategoryClassificationServiceFactory::GetForProfileIfExists(
          profile.get()));
}

// Tests that when History Sync is already enabled, granting Helios consent
// (`prefs::kIOSBwgConsent`) immediately warms up
// `InProcessCategoryClassificationService` via
// `OnSuggestionsPreferenceChanged()`.
TEST_F(ContextualCueingTabHelperTest,
       WarmsUpOnDeviceClassifierUponHeliosConsentWhenHistorySyncEnabled) {
  std::unique_ptr<TestProfileIOS> profile = BuildLazyClassifierTestProfile(
      /*consented=*/false, /*history_sync_enabled=*/true);
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile.get());
  web_state.SetCurrentURL(GURL("chrome://newtab/"));
  ContextualCueingTabHelper::CreateForWebState(&web_state);

  EXPECT_FALSE(
      InProcessCategoryClassificationServiceFactory::GetForProfileIfExists(
          profile.get()));

  profile->GetPrefs()->SetBoolean(prefs::kIOSBwgConsent, true);
  EXPECT_TRUE(
      InProcessCategoryClassificationServiceFactory::GetForProfileIfExists(
          profile.get()));
}

// Tests that disabling suggestions through the `ChromeSuggestionsSettings`
// enterprise policy mid-session invalidates a presented cue and removes its
// infobar.
TEST_F(ContextualCueingTabHelperTest,
       ChromeSuggestionsPolicyDisabledDismissesPresentedCue) {
  web_state_->SetCurrentURL(GURL("https://example.com/store/item123"));
  web_state_->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  InfoBarManagerImpl::CreateForWebState(web_state_.get());
  infobars::InfoBarManager* infobar_manager =
      InfoBarManagerImpl::FromWebState(web_state_.get());

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  NotifyContextualCueReceived(tab_helper, CreatePresentableCue());
  ASSERT_EQ(infobar_manager->infobars().size(), 1u);
  ASSERT_EQ(observer.invalidated_call_count_, 0);

  profile_->GetPrefs()->SetInteger(
      optimization_guide::prefs::kChromeSuggestionsSettings,
      static_cast<int>(optimization_guide::prefs::
                           ChromeSuggestionsSettingsPolicyState::kDisabled));

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_EQ(infobar_manager->infobars().size(), 0u);
  EXPECT_EQ(observer.invalidated_call_count_, 1);

  tab_helper->RemoveObserver(&observer);
}

// Tests that disabling History Sync mid-session invalidates an active cue and
// clears classification state.
TEST_F(ContextualCueingTabHelperTest, DisablingHistorySyncDismissesActiveCue) {
  const GURL test_url("https://example.com/store/item123");
  web_state_->SetCurrentURL(test_url);

  fake_page_classification_service_->SetCannedCategories(
      std::vector<page_content_annotations::Category>{
          {page_content_annotations::CategoryType::kShopping, 0.85f}});
  auto response = CreateTestCueResponse("Buy Boots", "Shop Deals");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  TestCueingObserver observer;
  tab_helper->AddObserver(&observer);

  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));
  EXPECT_EQ(observer.invalidated_call_count_, 0);

  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  sync_service->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, syncer::UserSelectableTypeSet());
  sync_service->FireStateChanged();

  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  EXPECT_EQ(observer.invalidated_call_count_, 1);

  tab_helper->RemoveObserver(&observer);
}

// Tests that `InProcessCategoryClassificationService` is not warmed up when
// `PageClassificationMode` is `kVerticalsOnly`.
TEST_F(ContextualCueingTabHelperTest,
       DoesNotWarmUpOnDeviceClassifierInVerticalsOnlyMode) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kGeminiContextualSuggestionsCues, CreateCuesFeatureParams()},
       {kPageActionMenu, {}},
       {kPageClassification,
        {{kPageClassificationModeParam, "verticals_only"}}}},
      {});

  std::unique_ptr<TestProfileIOS> profile = BuildLazyClassifierTestProfile(
      /*consented=*/true, /*history_sync_enabled=*/true);
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile.get());
  ContextualCueingTabHelper::CreateForWebState(&web_state);

  EXPECT_FALSE(
      InProcessCategoryClassificationServiceFactory::GetForProfileIfExists(
          profile.get()));
}

// Tests that showing a cue after visible-tab classification records form
// factor, category, and latency, and that a terminal click interaction is
// recorded once even if the cue is invalidated before clicking or clicked
// twice.
TEST_F(ContextualCueingTabHelperTest,
       BeginCuePresentationAndClickedRecordsCoreMetricsOnce) {
  base::HistogramTester histogram_tester;

  const GURL url("https://example.com/product");
  web_state_->SetCurrentURL(url);
  web_state_->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  InfoBarManagerImpl::CreateForWebState(web_state_.get());

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing,
      CreateTestCueResponse("Buy now", "Explore deals"),
      "optimization_guide.proto.ContextualCueingResponse");
  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};
  OnPageClassified(tab_helper, url, categories);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  histogram_tester.ExpectUniqueSample(kContextualCueFormFactorShownHistogram,
                                      CueFormFactor::kAnchoredMessage, 1);
  histogram_tester.ExpectUniqueSample(kContextualCueShownCategoryHistogram,
                                      IOSContextualCueCategory::kShopping, 1);
  histogram_tester.ExpectTotalCount(kContextualCueShownLatencyHistogram, 1);

  // Clicking after the cue is invalidated still attributes form factor and
  // category from the shown snapshot, and only records once per presentation.
  web_state_->WasHidden();
  ASSERT_FALSE(tab_helper->GetContextualCue().has_value());

  tab_helper->RecordCueClicked();
  tab_helper->RecordCueClicked();
  tab_helper->RecordCueDismissed();

  histogram_tester.ExpectUniqueSample(kContextualCueInteractionHistogram,
                                      ContextualCueingInteraction::kCueClicked,
                                      1);
  histogram_tester.ExpectUniqueSample(kContextualCueInteractionInfobarHistogram,
                                      ContextualCueingInteraction::kCueClicked,
                                      1);
  histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionShoppingHistogram,
      ContextualCueingInteraction::kCueClicked, 1);
}

// Tests that an eligible Travel classification flows through
// ContextualCueingEvaluator to present a cue and record Travel shown and
// interaction metrics.
TEST_F(ContextualCueingTabHelperTest,
       TravelClassificationTriggersCueAndRecordsTravelMetrics) {
  base::test::ScopedFeatureList scoped_feature_list;
  InitFeatureListWithExtraParams(scoped_feature_list,
                                 {{kTravelClassifierThreshold.name, "0.5"}});
  base::HistogramTester histogram_tester;

  const GURL url("https://example.com/flights/sfo-jfk");
  web_state_->SetCurrentURL(url);
  web_state_->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  InfoBarManagerImpl::CreateForWebState(web_state_.get());

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing,
      CreateTestCueResponse("Plan your trip", "Compare flights"),
      "optimization_guide.proto.ContextualCueingResponse");
  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kTravel, 0.85f}};
  OnPageClassified(tab_helper, url, categories);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  EXPECT_EQ(tab_helper->GetActiveCategoryType(),
            page_content_annotations::CategoryType::kTravel);
  histogram_tester.ExpectUniqueSample(kContextualCueShownCategoryHistogram,
                                      IOSContextualCueCategory::kTravel, 1);

  tab_helper->RecordCueClicked();
  histogram_tester.ExpectUniqueSample(kContextualCueInteractionTravelHistogram,
                                      ContextualCueingInteraction::kCueClicked,
                                      1);
}

// Tests that a dismissal notification received after the cue was invalidated
// programmatically records neither a dismissal interaction nor a dismissal with
// the cap tracker.
TEST_F(ContextualCueingTabHelperTest, DismissalAfterInvalidationIsNotRecorded) {
  base::HistogramTester histogram_tester;
  web_state_->SetCurrentURL(GURL("https://example.com/product"));

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->SetContextualCueForTesting(CreatePresentableCue());
  SetCueState(tab_helper, ContextualCueUiType::kMessage,
              page_content_annotations::CategoryType::kShopping);
  ASSERT_TRUE(tab_helper->BeginCuePresentation());

  // Hiding the tab invalidates the cue and tears down its UI.
  web_state_->WasHidden();
  ASSERT_FALSE(tab_helper->GetContextualCue().has_value());
  tab_helper->RecordCueDismissed();

  histogram_tester.ExpectTotalCount(kContextualCueInteractionHistogram, 0);
  ContextualCueingCapTrackerService* cap_service =
      ContextualCueingCapTrackerServiceFactory::GetForProfile(profile_.get());
  EXPECT_EQ(cap_service->GetCueUiTypeForCategory(
                page_content_annotations::CategoryType::kShopping),
            ContextualCueUiType::kMessage);
}

// Tests that a cue that timed out is not recorded as a dismissal for either the
// cap tracker or interaction metrics, and ends the presentation.
TEST_F(ContextualCueingTabHelperTest, TimedOutCueIsNotRecordedAsDismissed) {
  base::HistogramTester histogram_tester;
  web_state_->SetCurrentURL(GURL("https://example.com/product"));

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->SetContextualCueForTesting(CreatePresentableCue());
  SetCueState(tab_helper, ContextualCueUiType::kMessage,
              page_content_annotations::CategoryType::kShopping);
  ASSERT_TRUE(tab_helper->BeginCuePresentation());

  tab_helper->RecordCueTimedOut();
  EXPECT_FALSE(tab_helper->HasActiveCuePresentationForTesting());
  // The presentation ended, so a later dismissal is not recorded either.
  tab_helper->RecordCueDismissed();

  histogram_tester.ExpectTotalCount(kContextualCueInteractionHistogram, 0);
  ContextualCueingCapTrackerService* cap_service =
      ContextualCueingCapTrackerServiceFactory::GetForProfile(profile_.get());
  EXPECT_EQ(cap_service->GetCueUiTypeForCategory(
                page_content_annotations::CategoryType::kShopping),
            ContextualCueUiType::kMessage);
  for (size_t i = 0; i <= cap_service->config().min_page_count_between_nudges;
       ++i) {
    cap_service->RecordPageNavigation();
  }
  EXPECT_EQ(cap_service->CanShowNudge(GURL("https://other.com/page")),
            ContextualCueingDecision::kNotEnoughTimeSinceLastCue);
}

// Tests that the chip collapsing into its badge keeps the presentation active,
// so that a later tap on the badge is still recorded as a click.
TEST_F(ContextualCueingTabHelperTest, ChipCollapseKeepsPresentationForClick) {
  base::HistogramTester histogram_tester;
  web_state_->SetCurrentURL(GURL("https://example.com/product"));

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->SetContextualCueForTesting(CreatePresentableCue());
  SetCueState(tab_helper, ContextualCueUiType::kOmniboxChip,
              page_content_annotations::CategoryType::kShopping);
  ASSERT_TRUE(tab_helper->BeginCuePresentation());

  tab_helper->OnCueChipCollapsed();
  EXPECT_TRUE(tab_helper->HasActiveCuePresentationForTesting());
  histogram_tester.ExpectTotalCount(kContextualCueInteractionHistogram, 0);

  tab_helper->RecordCueClicked();
  histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionOmniboxChipHistogram,
      ContextualCueingInteraction::kCueClicked, 1);
  EXPECT_FALSE(tab_helper->HasActiveCuePresentationForTesting());
}

// Tests that swiping away a banner that is still shown after a navigation
// started but did not commit is recorded as a dismissal, both as an interaction
// and with the cap tracker.
TEST_F(ContextualCueingTabHelperTest,
       BannerDismissalAfterUncommittedNavigationIsRecorded) {
  base::HistogramTester histogram_tester;
  web_state_->SetCurrentURL(GURL("https://example.com/product"));
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->SetContextualCueForTesting(CreatePresentableCue());
  SetCueState(tab_helper, ContextualCueUiType::kMessage,
              page_content_annotations::CategoryType::kShopping);
  ASSERT_TRUE(tab_helper->BeginCuePresentation());

  web::FakeNavigationContext uncommitted_context;
  uncommitted_context.SetIsSameDocument(false);
  uncommitted_context.SetHasCommitted(false);
  web::WebStateObserver* observer = tab_helper;
  observer->DidStartNavigation(web_state_.get(), &uncommitted_context);
  observer->DidFinishNavigation(web_state_.get(), &uncommitted_context);
  tab_helper->RecordCueDismissed();

  histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionInfobarHistogram,
      ContextualCueingInteraction::kCueDismissed, 1);
  ContextualCueingCapTrackerService* cap_service =
      ContextualCueingCapTrackerServiceFactory::GetForProfile(profile_.get());
  EXPECT_EQ(cap_service->GetCueUiTypeForCategory(
                page_content_annotations::CategoryType::kShopping),
            ContextualCueUiType::kOmniboxChip);
}

// Tests that a hidden background tab does not classify or call MES on page
// load, and instead defers classification until the tab is shown.
TEST_F(ContextualCueingTabHelperTest,
       PageLoadedWhileHiddenDefersClassificationUntilShown) {
  base::HistogramTester histogram_tester;

  const GURL url("https://example.com/article");
  web_state_->SetCurrentURL(url);
  web_state_->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  InfoBarManagerImpl::CreateForWebState(web_state_.get());
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  web_state_->WasHidden();
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing,
      CreateTestCueResponse("Buy now", "Explore deals"),
      "optimization_guide.proto.ContextualCueingResponse");
  std::vector<page_content_annotations::Category> categories = {
      {page_content_annotations::CategoryType::kShopping, 0.85f}};
  OnPageClassified(tab_helper, url, categories);

  EXPECT_FALSE(
      fake_page_classification_service_->last_classified_web_state_id_.valid());
  EXPECT_FALSE(fake_opt_guide_service_->last_request().has_value());
  EXPECT_FALSE(tab_helper->GetCategories().has_value());
  EXPECT_FALSE(tab_helper->GetContextualCue().has_value());
  histogram_tester.ExpectTotalCount(kContextualCueFormFactorShownHistogram, 0);

  // Showing the tab starts classification, calls MES, and records latency from
  // when classification started on the visible tab.
  web_state_->WasShown();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->GetContextualCue().has_value(); }));

  EXPECT_EQ(fake_page_classification_service_->last_classified_web_state_id_,
            web_state_->GetUniqueIdentifier());
  EXPECT_TRUE(fake_opt_guide_service_->last_request().has_value());
  histogram_tester.ExpectUniqueSample(kContextualCueFormFactorShownHistogram,
                                      CueFormFactor::kAnchoredMessage, 1);
  histogram_tester.ExpectUniqueSample(kContextualCueShownCategoryHistogram,
                                      IOSContextualCueCategory::kShopping, 1);
  histogram_tester.ExpectTotalCount(kContextualCueShownLatencyHistogram, 1);
}

// Tests that terminal interactions are logged at most once per presentation
// even while `cue_` remains populated (repeated click, click after dismiss, or
// dismiss after click).
TEST_F(ContextualCueingTabHelperTest,
       TerminalInteractionLoggedAtMostOnceWhileCuePopulated) {
  base::HistogramTester histogram_tester;

  const GURL url("https://example.com/product");
  web_state_->SetCurrentURL(url);
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  // Click twice while `cue_` is still populated.
  tab_helper->SetContextualCueForTesting(CreatePresentableCue());
  SetCueState(tab_helper, ContextualCueUiType::kMessage,
              page_content_annotations::CategoryType::kShopping);
  ASSERT_TRUE(tab_helper->BeginCuePresentation());
  ASSERT_TRUE(tab_helper->GetContextualCue().has_value());

  tab_helper->RecordCueClicked();
  tab_helper->RecordCueClicked();
  tab_helper->RecordCueDismissed();

  histogram_tester.ExpectUniqueSample(kContextualCueInteractionHistogram,
                                      ContextualCueingInteraction::kCueClicked,
                                      1);
  histogram_tester.ExpectUniqueSample(kContextualCueInteractionInfobarHistogram,
                                      ContextualCueingInteraction::kCueClicked,
                                      1);
  histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionShoppingHistogram,
      ContextualCueingInteraction::kCueClicked, 1);

  // Start a new presentation, dismiss it, then click while `cue_` is still set.
  base::HistogramTester dismiss_histogram_tester;
  ASSERT_TRUE(tab_helper->BeginCuePresentation());
  ASSERT_TRUE(tab_helper->GetContextualCue().has_value());

  tab_helper->RecordCueDismissed();
  tab_helper->RecordCueClicked();

  dismiss_histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionHistogram,
      ContextualCueingInteraction::kCueDismissed, 1);
  dismiss_histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionInfobarHistogram,
      ContextualCueingInteraction::kCueDismissed, 1);
  dismiss_histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionShoppingHistogram,
      ContextualCueingInteraction::kCueDismissed, 1);
}

// Tests that navigating to a new page or opting out of Gemini suggestions
// clears active presentation metrics state so later interactions emit nothing.
TEST_F(ContextualCueingTabHelperTest,
       NavigationAndOptOutClearShownCueMetricsState) {
  base::HistogramTester histogram_tester;

  const GURL url("https://example.com/page1");
  web_state_->SetCurrentURL(url);
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->SetContextualCueForTesting(CreatePresentableCue());
  SetCueState(tab_helper, ContextualCueUiType::kMessage,
              page_content_annotations::CategoryType::kEducation);
  ASSERT_TRUE(tab_helper->BeginCuePresentation());

  // Navigate to a new page; subsequent click/dismiss must not log.
  const GURL next_url("https://example.com/page2");
  web_state_->SetCurrentURL(next_url);
  web::FakeNavigationContext nav_context;
  nav_context.SetUrl(next_url);
  nav_context.SetHasCommitted(true);
  web_state_->OnNavigationFinished(&nav_context);

  tab_helper->RecordCueClicked();
  tab_helper->RecordCueDismissed();
  histogram_tester.ExpectTotalCount(kContextualCueInteractionHistogram, 0);

  // Show another cue, opt out via pref, then click/dismiss must not log.
  tab_helper->SetContextualCueForTesting(CreatePresentableCue());
  SetCueState(tab_helper, ContextualCueUiType::kMessage,
              page_content_annotations::CategoryType::kEducation);
  ASSERT_TRUE(tab_helper->BeginCuePresentation());
  profile_->GetPrefs()->SetBoolean(prefs::kIOSGeminiSuggestionsSetting, false);

  tab_helper->RecordCueClicked();
  tab_helper->RecordCueDismissed();
  histogram_tester.ExpectTotalCount(kContextualCueInteractionHistogram, 0);
}

// Tests that omnibox chip cues record chip form factor on show and chip
// interaction metrics (without infobar user actions) on dismissal.
TEST_F(ContextualCueingTabHelperTest,
       OmniboxChipCueShownAndDismissedRecordsChipMetrics) {
  base::HistogramTester histogram_tester;

  const GURL url("https://example.com/study");
  web_state_->SetCurrentURL(url);
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->SetContextualCueForTesting(CreatePresentableCue());
  SetCueState(tab_helper, ContextualCueUiType::kOmniboxChip,
              page_content_annotations::CategoryType::kEducation);

  ASSERT_TRUE(tab_helper->BeginCuePresentation());
  histogram_tester.ExpectUniqueSample(kContextualCueFormFactorShownHistogram,
                                      CueFormFactor::kChip, 1);
  histogram_tester.ExpectUniqueSample(kContextualCueShownCategoryHistogram,
                                      IOSContextualCueCategory::kEducation, 1);

  tab_helper->RecordCueDismissed();
  tab_helper->RecordCueDismissed();

  histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionHistogram,
      ContextualCueingInteraction::kCueDismissed, 1);
  histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionOmniboxChipHistogram,
      ContextualCueingInteraction::kCueDismissed, 1);
  histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionEducationHistogram,
      ContextualCueingInteraction::kCueDismissed, 1);
  histogram_tester.ExpectTotalCount(kContextualCueInteractionInfobarHistogram,
                                    0);
}

// Tests that opening the settings sheet from a banner ends the cue
// presentation without recording a dismissal for either the cap tracker or
// interaction metrics, and that "Edit prompt" is then recorded once as the
// interaction of that presentation, without counting as a click.
TEST_F(ContextualCueingTabHelperTest,
       SettingsSheetEditPromptRecordsInteractionOnly) {
  base::HistogramTester histogram_tester;

  web_state_->SetCurrentURL(GURL("https://example.com/study"));
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->SetContextualCueForTesting(CreatePresentableCue());
  SetCueState(tab_helper, ContextualCueUiType::kMessage,
              page_content_annotations::CategoryType::kEducation);
  ASSERT_TRUE(tab_helper->BeginCuePresentation());

  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSGeminiContextualCueChipUsed))
      .Times(0);
  EXPECT_CALL(*mock_tracker_,
              Dismissed(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .Times(1);

  tab_helper->RecordCueSettingsSheetOpened();

  EXPECT_FALSE(tab_helper->HasActiveCuePresentationForTesting());
  histogram_tester.ExpectTotalCount(kContextualCueInteractionHistogram, 0);
  ContextualCueingCapTrackerService* cap_service =
      ContextualCueingCapTrackerServiceFactory::GetForProfile(profile_.get());
  EXPECT_EQ(cap_service->GetCueUiTypeForCategory(
                page_content_annotations::CategoryType::kEducation),
            ContextualCueUiType::kMessage);
  for (size_t i = 0; i <= cap_service->config().min_page_count_between_nudges;
       ++i) {
    cap_service->RecordPageNavigation();
  }
  EXPECT_EQ(cap_service->CanShowNudge(GURL("https://other.com/page")),
            ContextualCueingDecision::kNotEnoughTimeSinceLastCue);

  // Only the first action taken in the sheet is recorded, so a trailing sheet
  // dismissal after "Edit prompt" does not notify the cap tracker either.
  tab_helper->RecordCueEditPrompt();
  tab_helper->RecordCueEditPrompt();
  tab_helper->RecordCueSettingsSheetDismissed();

  EXPECT_EQ(cap_service->GetCueUiTypeForCategory(
                page_content_annotations::CategoryType::kEducation),
            ContextualCueUiType::kMessage);
  histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionHistogram,
      ContextualCueingInteraction::kCueEditPrompt, 1);
  histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionInfobarHistogram,
      ContextualCueingInteraction::kCueEditPrompt, 1);
  histogram_tester.ExpectUniqueSample(
      kContextualCueInteractionEducationHistogram,
      ContextualCueingInteraction::kCueEditPrompt, 1);
}

// Tests that "Manage suggestions" and dismissing the settings sheet are
// recorded as the interaction of the cue presentation the sheet was opened
// from, and that dismissing the sheet also counts as a cap-tracker dismissal.
TEST_F(ContextualCueingTabHelperTest,
       SettingsSheetOutcomeRecordsInteractionForOpeningCue) {
  web_state_->SetCurrentURL(GURL("https://example.com/product"));
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->SetContextualCueForTesting(CreatePresentableCue());
  SetCueState(tab_helper, ContextualCueUiType::kMessage,
              page_content_annotations::CategoryType::kShopping);
  ContextualCueingCapTrackerService* cap_service =
      ContextualCueingCapTrackerServiceFactory::GetForProfile(profile_.get());

  {
    base::HistogramTester histogram_tester;
    ASSERT_TRUE(tab_helper->BeginCuePresentation());
    tab_helper->RecordCueSettingsSheetOpened();
    tab_helper->RecordCueSuggestionsSettings();

    EXPECT_EQ(cap_service->GetCueUiTypeForCategory(
                  page_content_annotations::CategoryType::kShopping),
              ContextualCueUiType::kMessage);
    histogram_tester.ExpectUniqueSample(
        kContextualCueInteractionInfobarHistogram,
        ContextualCueingInteraction::kCueSuggestionsSettings, 1);
    histogram_tester.ExpectUniqueSample(
        kContextualCueInteractionShoppingHistogram,
        ContextualCueingInteraction::kCueSuggestionsSettings, 1);
  }

  {
    base::HistogramTester histogram_tester;
    ASSERT_TRUE(tab_helper->BeginCuePresentation());
    tab_helper->RecordCueSettingsSheetOpened();
    tab_helper->RecordCueSettingsSheetDismissed();

    EXPECT_EQ(cap_service->GetCueUiTypeForCategory(
                  page_content_annotations::CategoryType::kShopping),
              ContextualCueUiType::kOmniboxChip);
    for (size_t i = 0; i <= cap_service->config().min_page_count_between_nudges;
         ++i) {
      cap_service->RecordPageNavigation();
    }
    EXPECT_EQ(cap_service->CanShowNudge(GURL("https://other.com/page")),
              ContextualCueingDecision::kNotEnoughTimeSinceLastDismissal);
    histogram_tester.ExpectUniqueSample(
        kContextualCueInteractionInfobarHistogram,
        ContextualCueingInteraction::kCueDismissed, 1);
  }
}

// Tests that settings sheet outcomes record nothing (neither interaction
// metrics nor cap-tracker dismissal) when the sheet was not opened from an
// active cue presentation, when a new cue was shown since, or when the sheet
// went away without the user acting on it.
TEST_F(ContextualCueingTabHelperTest,
       SettingsSheetOutcomeWithoutOpeningCueIsNotRecorded) {
  base::HistogramTester histogram_tester;

  web_state_->SetCurrentURL(GURL("https://example.com/product"));
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  tab_helper->SetContextualCueForTesting(CreatePresentableCue());
  SetCueState(tab_helper, ContextualCueUiType::kMessage,
              page_content_annotations::CategoryType::kShopping);

  tab_helper->RecordCueSettingsSheetOpened();
  tab_helper->RecordCueSuggestionsSettings();

  ASSERT_TRUE(tab_helper->BeginCuePresentation());
  tab_helper->RecordCueSettingsSheetOpened();
  ASSERT_TRUE(tab_helper->BeginCuePresentation());
  tab_helper->RecordCueEditPrompt();
  tab_helper->RecordCueSettingsSheetDismissed();

  // The sheet went away without the user acting on it.
  tab_helper->RecordCueSettingsSheetOpened();
  tab_helper->ResetCueSettingsSheetState();
  tab_helper->RecordCueSettingsSheetDismissed();

  histogram_tester.ExpectTotalCount(kContextualCueInteractionHistogram, 0);
  ContextualCueingCapTrackerService* cap_service =
      ContextualCueingCapTrackerServiceFactory::GetForProfile(profile_.get());
  EXPECT_EQ(cap_service->GetCueUiTypeForCategory(
                page_content_annotations::CategoryType::kShopping),
            ContextualCueUiType::kMessage);
}

class ContextualCueingTabHelperUkmTest : public ContextualCueingTabHelperTest {
 protected:
  ContextualCueingTabHelperUkmTest()
      : ContextualCueingTabHelperTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ContextualCueingTabHelperTest::SetUp();
    ukm::InitializeSourceUrlRecorderForWebState(web_state_.get());
  }

  // Commits a navigation on `web_state` so `ukm_url_recorder` mints (for
  // cross-document navigations) and returns the document UKM `SourceId`.
  ukm::SourceId CommitUkmNavigation(web::FakeWebState* web_state,
                                    const GURL& url,
                                    bool is_same_document = false) {
    web_state->SetCurrentURL(url);
    web::FakeNavigationContext nav_context;
    nav_context.SetUrl(url);
    nav_context.SetHasCommitted(true);
    nav_context.SetIsSameDocument(is_same_document);
    web_state->OnNavigationStarted(&nav_context);
    web_state->OnNavigationFinished(&nav_context);
    return ukm::GetSourceIdForWebStateDocument(web_state);
  }

  ukm::SourceId CommitUkmNavigation(const GURL& url,
                                    bool is_same_document = false) {
    return CommitUkmNavigation(web_state_.get(), url, is_same_document);
  }

  // Feeds an eligible shopping classification to `tab_helper` and waits until
  // model execution delivers a cue notification (using `ScopedObservation`).
  bool ClassifyAndWaitForCueResponse(ContextualCueingTabHelper* tab_helper,
                                     const GURL& url) {
    TestCueingObserver observer;
    base::ScopedObservation<ContextualCueingTabHelper,
                            ContextualCueingTabHelper::Observer>
        observation(&observer);
    observation.Observe(tab_helper);
    OnPageClassified(
        tab_helper, url,
        {{page_content_annotations::CategoryType::kShopping, 0.9f}});
    return base::test::RunUntil(
        [&]() { return observer.cue_call_count_ == 1; });
  }

  // Populates `tab_helper` with `cue` and begins presentation on a message UI.
  bool BeginTestCuePresentation(ContextualCueingTabHelper* tab_helper,
                                optimization_guide::proto::ContextualCue cue) {
    tab_helper->SetContextualCueForTesting(std::move(cue));
    SetCueState(tab_helper, ContextualCueUiType::kMessage,
                page_content_annotations::CategoryType::kShopping);
    return tab_helper->BeginCuePresentation();
  }

  bool BeginTestCuePresentation(ContextualCueingTabHelper* tab_helper) {
    return BeginTestCuePresentation(tab_helper, CreatePresentableCue());
  }

  // Drains already-posted tasks on the current sequence so cancelled callbacks
  // have a chance to run before assertions execute.
  void FlushCurrentSequence() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  ukm::TestAutoSetUkmRecorder ukm_recorder_;
};

// Tests that a model punt (`contextual_cues_size() == 0`) records `kNoCues` to
// both UMA and `ContextualCueing.CueShown` UKM.
TEST_F(ContextualCueingTabHelperUkmTest, ModelPuntLogsNoCuesToUmaAndUkm) {
  base::HistogramTester histogram_tester;
  const GURL url("https://example.com/product/punt");
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  const ukm::SourceId source_id = CommitUkmNavigation(url);
  ASSERT_NE(source_id, ukm::kInvalidSourceId);

  optimization_guide::proto::ContextualCueingResponse empty_response;
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing,
      empty_response, "optimization_guide.proto.ContextualCueingResponse");
  ASSERT_TRUE(ClassifyAndWaitForCueResponse(tab_helper, url));

  histogram_tester.ExpectUniqueSample(kContextualCueingDecisionHistogram,
                                      ContextualCueingDecision::kNoCues, 1);

  using UkmEntry = ukm::builders::ContextualCueing_CueShown;
  auto entries = ukm_recorder_.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->source_id, source_id);
  ukm_recorder_.ExpectEntryMetric(
      entries[0], UkmEntry::kProactiveCueDecisionName,
      static_cast<int64_t>(ContextualCueingDecision::kNoCues));
  EXPECT_FALSE(ukm_recorder_.EntryHasMetric(
      entries[0], UkmEntry::kSuggestedCujCategoryName));
  EXPECT_FALSE(ukm_recorder_.EntryHasMetric(
      entries[0], UkmEntry::kProactiveCueLatencyAfterPageLoadName));
}

// Tests that a model execution failure logs `kModelExecutionFailed` to both UMA
// and UKM.
TEST_F(ContextualCueingTabHelperUkmTest, ModelFailureLogsToUmaAndUkm) {
  base::HistogramTester histogram_tester;
  const GURL url("https://example.com/product/error");
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  const ukm::SourceId source_id = CommitUkmNavigation(url);

  fake_opt_guide_service_->SetError(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, 1);
  ASSERT_TRUE(ClassifyAndWaitForCueResponse(tab_helper, url));

  histogram_tester.ExpectUniqueSample(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kModelExecutionFailed, 1);
  using UkmEntry = ukm::builders::ContextualCueing_CueShown;
  auto entries = ukm_recorder_.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->source_id, source_id);
  ukm_recorder_.ExpectEntryMetric(
      entries[0], UkmEntry::kProactiveCueDecisionName,
      static_cast<int64_t>(ContextualCueingDecision::kModelExecutionFailed));
}

// Tests that a model response proto parse failure logs
// `kModelExecutionResponseFailedToParse` to both UMA and UKM.
TEST_F(ContextualCueingTabHelperUkmTest, ModelParseFailureLogsToUmaAndUkm) {
  base::HistogramTester histogram_tester;
  const GURL url("https://example.com/product/parse-error");
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  const ukm::SourceId source_id = CommitUkmNavigation(url);

  optimization_guide::proto::ContextualCueingResponse response =
      CreateTestCueResponse("Compare prices", "Compare");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.UnexpectedType");
  ASSERT_TRUE(ClassifyAndWaitForCueResponse(tab_helper, url));

  histogram_tester.ExpectUniqueSample(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kModelExecutionResponseFailedToParse, 1);
  using UkmEntry = ukm::builders::ContextualCueing_CueShown;
  auto entries = ukm_recorder_.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->source_id, source_id);
  ukm_recorder_.ExpectEntryMetric(
      entries[0], UkmEntry::kProactiveCueDecisionName,
      static_cast<int64_t>(
          ContextualCueingDecision::kModelExecutionResponseFailedToParse));
}

class ContextualCueingTabHelperUkmWithoutOptGuideTest
    : public ContextualCueingTabHelperUkmTest {
 protected:
  void AddTestingFactories(TestProfileIOS::Builder& builder) override {
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        OptimizationGuideServiceFactory::TestingFactory());
  }
};

// Tests that when `OptimizationGuideService` is unavailable, initial and
// subsequent page loads both log `kModelExecutionUnavailable` to UMA and UKM.
TEST_F(ContextualCueingTabHelperUkmWithoutOptGuideTest,
       ModelExecutionUnavailableLogsToUmaAndUkmOnSubsequentPageLoads) {
  base::HistogramTester histogram_tester;
  ASSERT_EQ(OptimizationGuideServiceFactory::GetForProfile(profile_.get()),
            nullptr);

  fake_page_classification_service_->SetCannedCategories(
      std::vector<page_content_annotations::Category>{
          {page_content_annotations::CategoryType::kShopping, 0.9f}});

  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  const GURL url("https://example.com/product/unavailable");
  const ukm::SourceId source_id = CommitUkmNavigation(url);
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  // A subsequent page load without navigating or cancelling in between should
  // still attempt execution and log `kModelExecutionUnavailable`.
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);

  histogram_tester.ExpectUniqueSample(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kModelExecutionUnavailable, 2);

  using UkmEntry = ukm::builders::ContextualCueing_CueShown;
  auto entries = ukm_recorder_.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 2u);
  EXPECT_EQ(entries[0]->source_id, source_id);
  EXPECT_EQ(entries[1]->source_id, source_id);
  ukm_recorder_.ExpectEntryMetric(
      entries[0], UkmEntry::kProactiveCueDecisionName,
      static_cast<int64_t>(
          ContextualCueingDecision::kModelExecutionUnavailable));
  ukm_recorder_.ExpectEntryMetric(
      entries[1], UkmEntry::kProactiveCueDecisionName,
      static_cast<int64_t>(
          ContextualCueingDecision::kModelExecutionUnavailable));
}

// Tests that unsupported fulfillment surface and empty prompt responses record
// `kUnknownFulfillmentSurface` and `kMissingAnchoredMessageText` to UMA and
// UKM.
TEST_F(ContextualCueingTabHelperUkmTest,
       UnsupportedSurfaceAndEmptyPromptLogToUmaAndUkm) {
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  using UkmEntry = ukm::builders::ContextualCueing_CueShown;

  // Missing fulfillment surface.
  {
    base::HistogramTester histogram_tester;
    const GURL url("https://example.com/product/unknown-surface");
    const ukm::SourceId source_id = CommitUkmNavigation(url);
    optimization_guide::proto::ContextualCueingResponse response;
    auto* cue = response.add_contextual_cues();
    cue->mutable_anchored_message_cue()->set_anchored_message_text("Compare");
    cue->mutable_anchored_message_cue()->set_action_text("Compare");
    fake_opt_guide_service_->SetResponse(
        optimization_guide::ModelBasedCapabilityKey::kContextualCueing,
        response, "optimization_guide.proto.ContextualCueingResponse");
    ASSERT_TRUE(ClassifyAndWaitForCueResponse(tab_helper, url));

    histogram_tester.ExpectUniqueSample(
        kContextualCueingDecisionHistogram,
        ContextualCueingDecision::kUnknownFulfillmentSurface, 1);
    auto entries = ukm_recorder_.GetEntriesByName(UkmEntry::kEntryName);
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0]->source_id, source_id);
    ukm_recorder_.ExpectEntryMetric(
        entries[0], UkmEntry::kProactiveCueDecisionName,
        static_cast<int64_t>(
            ContextualCueingDecision::kUnknownFulfillmentSurface));
  }

  // Empty prompt on Gemini in Chrome surface.
  {
    base::HistogramTester histogram_tester;
    const GURL url("https://example.com/product/empty-prompt");
    const ukm::SourceId source_id = CommitUkmNavigation(url);
    optimization_guide::proto::ContextualCueingResponse response =
        CreateTestCueResponse("Compare prices", "Compare", /*prompt=*/"");
    fake_opt_guide_service_->SetResponse(
        optimization_guide::ModelBasedCapabilityKey::kContextualCueing,
        response, "optimization_guide.proto.ContextualCueingResponse");
    ASSERT_TRUE(ClassifyAndWaitForCueResponse(tab_helper, url));

    histogram_tester.ExpectUniqueSample(
        kContextualCueingDecisionHistogram,
        ContextualCueingDecision::kMissingAnchoredMessageText, 1);
    auto entries = ukm_recorder_.GetEntriesByName(UkmEntry::kEntryName);
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_EQ(entries[1]->source_id, source_id);
    ukm_recorder_.ExpectEntryMetric(
        entries[1], UkmEntry::kProactiveCueDecisionName,
        static_cast<int64_t>(
            ContextualCueingDecision::kMissingAnchoredMessageText));
  }
}

// Tests that navigating to another document or hiding the tab mid-model-
// execution logs `kNoLongerActiveTabAfterModelExecution` attributed to the
// originating page's UKM source ID (not the new page's source ID).
TEST_F(ContextualCueingTabHelperUkmTest,
       NavigationAndTabHideMidModelExecutionLogToRequestSourceId) {
  base::HistogramTester histogram_tester;
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  auto response = CreateTestCueResponse("Compare prices", "Compare");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  // Cross-document navigation while model execution is in flight.
  const GURL origin_url("https://example.com/product/origin");
  const ukm::SourceId origin_source_id = CommitUkmNavigation(origin_url);
  OnPageClassified(tab_helper, origin_url,
                   {{page_content_annotations::CategoryType::kShopping, 0.9f}});

  const GURL next_url("https://example.com/product/destination");
  const ukm::SourceId next_source_id = CommitUkmNavigation(next_url);
  ASSERT_NE(next_source_id, origin_source_id);
  FlushCurrentSequence();

  // Tab hidden while model execution is in flight on `next_url`.
  OnPageClassified(tab_helper, next_url,
                   {{page_content_annotations::CategoryType::kShopping, 0.9f}});
  web_state_->WasHidden();
  FlushCurrentSequence();

  histogram_tester.ExpectUniqueSample(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kNoLongerActiveTabAfterModelExecution, 2);

  using UkmEntry = ukm::builders::ContextualCueing_CueShown;
  auto entries = ukm_recorder_.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 2u);
  EXPECT_EQ(entries[0]->source_id, origin_source_id);
  EXPECT_EQ(entries[1]->source_id, next_source_id);
  ukm_recorder_.ExpectEntryMetric(
      entries[0], UkmEntry::kProactiveCueDecisionName,
      static_cast<int64_t>(
          ContextualCueingDecision::kNoLongerActiveTabAfterModelExecution));
  ukm_recorder_.ExpectEntryMetric(
      entries[1], UkmEntry::kProactiveCueDecisionName,
      static_cast<int64_t>(
          ContextualCueingDecision::kNoLongerActiveTabAfterModelExecution));
}

// Tests that `BeginCuePresentation()` emits `ContextualCueing.CueShown` UKM
// with `kSuccess`, hashed `suggested_cuj`, and latency (without desktop
// multi-tab count fields), and that later decisions on the same document
// `source_id` (both non-`kSuccess` and a second `kSuccess`) do not overwrite
// the singular UKM entry.
TEST_F(ContextualCueingTabHelperUkmTest,
       CueShownRecordsSuccessCujHashAndLatencyAndPreservesSingularInvariant) {
  const GURL url("https://example.com/product/headphones");
  auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
  web::FakeNavigationManager* navigation_manager_ptr = navigation_manager.get();
  web_state_->SetNavigationManager(std::move(navigation_manager));
  InfoBarManagerImpl::CreateForWebState(web_state_.get());
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  const ukm::SourceId source_id = CommitUkmNavigation(url);
  navigation_manager_ptr->AddItem(url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* committed_item =
      navigation_manager_ptr->GetItemAtIndex(0);
  committed_item->SetTimestamp(base::Time::Now());
  navigation_manager_ptr->SetLastCommittedItem(committed_item);

  fake_page_classification_service_->set_auto_respond(false);
  auto response = CreateTestCueResponse("Compare prices", "Compare");
  response.mutable_contextual_cues(0)->set_suggested_cuj("SHOPPING_COMPARE");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  // Advance 500ms between navigation commit and PageLoaded, then 350ms during
  // classification, to verify UKM measures commit-to-shown latency (850ms).
  task_environment_.FastForwardBy(base::Milliseconds(500));
  tab_helper->PageLoaded(web_state_.get(),
                         web::PageLoadCompletionStatus::SUCCESS);
  task_environment_.FastForwardBy(base::Milliseconds(350));
  fake_page_classification_service_->RespondWithCategories(
      std::vector<page_content_annotations::Category>{
          {page_content_annotations::CategoryType::kShopping, 0.9f}});
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_helper->HasActiveCuePresentationForTesting(); }));

  using UkmEntry = ukm::builders::ContextualCueing_CueShown;
  auto entries = ukm_recorder_.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->source_id, source_id);
  ukm_recorder_.ExpectEntryMetric(
      entries[0], UkmEntry::kProactiveCueDecisionName,
      static_cast<int64_t>(ContextualCueingDecision::kSuccess));
  ukm_recorder_.ExpectEntryMetric(entries[0],
                                  UkmEntry::kSuggestedCujCategoryName,
                                  base::HashMetricName("SHOPPING_COMPARE"));
  ukm_recorder_.ExpectEntryMetric(
      entries[0], UkmEntry::kProactiveCueLatencyAfterPageLoadName, 850);
  EXPECT_FALSE(
      ukm_recorder_.EntryHasMetric(entries[0], UkmEntry::kMatchedTabCountName));
  EXPECT_FALSE(
      ukm_recorder_.EntryHasMetric(entries[0], UkmEntry::kMissingTabCountName));
  EXPECT_FALSE(ukm_recorder_.EntryHasMetric(
      entries[0], UkmEntry::kNavigatedAwayTabCountName));

  // A subsequent same-document navigation keeps the same UKM document
  // `source_id`. Even when it records a non-`kSuccess` decision to UMA
  // (`kNotEnoughPageLoadsSinceLastCue`), it must not emit a second
  // `ContextualCueing.CueShown` entry overwriting `kSuccess`.
  base::HistogramTester same_doc_histograms;
  const ukm::SourceId same_doc_source_id =
      CommitUkmNavigation(GURL("https://example.com/product/headphones-v2"),
                          /*is_same_document=*/true);
  ASSERT_EQ(same_doc_source_id, source_id);

  same_doc_histograms.ExpectUniqueSample(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kNotEnoughPageLoadsSinceLastCue, 1);
  EXPECT_EQ(ukm_recorder_.GetEntriesByName(UkmEntry::kEntryName).size(), 1u);

  // A second `kSuccess` presentation on the same document `source_id` must
  // also not emit a duplicate singular `ContextualCueing.CueShown` entry.
  ASSERT_TRUE(BeginTestCuePresentation(tab_helper));
  EXPECT_EQ(ukm_recorder_.GetEntriesByName(UkmEntry::kEntryName).size(), 1u);
}

// Tests that when a cue is shown on a document, a same-document navigation
// starts a new in-flight model execution request on the same UKM `source_id`,
// and a cross-document navigation cancels that request, the singular
// `ContextualCueing.CueShown` entry keeps `kSuccess` instead of being
// overwritten by `kNoLongerActiveTabAfterModelExecution`.
TEST_F(ContextualCueingTabHelperUkmTest,
       SameDocumentInFlightThenCrossDocumentNavPreservesSuccess) {
  base::test::ScopedFeatureList scoped_feature_list;
  InitFeatureListWithExtraParams(
      scoped_feature_list,
      {{kGeminiContextualSuggestionsCuesIgnoreThresholdsParam, "true"}});

  base::HistogramTester histogram_tester;
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  const ukm::SourceId origin_source_id =
      CommitUkmNavigation(GURL("https://example.com/product/origin"));
  ASSERT_TRUE(BeginTestCuePresentation(tab_helper));

  auto response = CreateTestCueResponse("Compare prices", "Compare");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");
  fake_page_classification_service_->SetCannedCategories(
      std::vector<page_content_annotations::Category>{
          {page_content_annotations::CategoryType::kShopping, 0.9f}});

  const ukm::SourceId same_doc_source_id =
      CommitUkmNavigation(GURL("https://example.com/product/origin-step2"),
                          /*is_same_document=*/true);
  ASSERT_EQ(same_doc_source_id, origin_source_id);

  const ukm::SourceId next_source_id =
      CommitUkmNavigation(GURL("https://example.com/product/destination"));
  ASSERT_NE(next_source_id, origin_source_id);
  FlushCurrentSequence();

  histogram_tester.ExpectBucketCount(kContextualCueingDecisionHistogram,
                                     ContextualCueingDecision::kSuccess, 1);
  histogram_tester.ExpectBucketCount(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kNoLongerActiveTabAfterModelExecution, 1);

  using UkmEntry = ukm::builders::ContextualCueing_CueShown;
  auto entries = ukm_recorder_.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->source_id, origin_source_id);
  ukm_recorder_.ExpectEntryMetric(
      entries[0], UkmEntry::kProactiveCueDecisionName,
      static_cast<int64_t>(ContextualCueingDecision::kSuccess));
}

// Tests that `ContextualCueing.CueShown` hashes `"Glic"` as
// `SuggestedCujCategory` when the server cue omits `suggested_cuj`.
TEST_F(ContextualCueingTabHelperUkmTest,
       CueShownFallsBackToDefaultGlicCujHash) {
  const GURL url("https://example.com/product/default-cuj");
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  const ukm::SourceId source_id = CommitUkmNavigation(url);

  optimization_guide::proto::ContextualCue cue = CreatePresentableCue();
  ASSERT_TRUE(cue.suggested_cuj().empty());
  ASSERT_TRUE(BeginTestCuePresentation(tab_helper, std::move(cue)));

  using UkmEntry = ukm::builders::ContextualCueing_CueShown;
  auto entries = ukm_recorder_.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->source_id, source_id);
  ukm_recorder_.ExpectEntryMetric(entries[0],
                                  UkmEntry::kSuggestedCujCategoryName,
                                  base::HashMetricName("Glic"));
  EXPECT_FALSE(ukm_recorder_.EntryHasMetric(
      entries[0], UkmEntry::kProactiveCueLatencyAfterPageLoadName));
}

// Tests that a cap-tracker rejection arriving after model execution records
// `kNotEnoughPageLoadsSinceLastCue` to both UMA and UKM.
TEST_F(ContextualCueingTabHelperUkmTest,
       CapRejectionAfterModelExecutionLogsDecisionToUmaAndUkm) {
  base::HistogramTester histogram_tester;
  const GURL url("https://example.com/product/capped");
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  const ukm::SourceId source_id = CommitUkmNavigation(url);

  auto response = CreateTestCueResponse("Compare prices", "Compare");
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, response,
      "optimization_guide.proto.ContextualCueingResponse");

  TestCueingObserver observer;
  base::ScopedObservation<ContextualCueingTabHelper,
                          ContextualCueingTabHelper::Observer>
      observation(&observer);
  observation.Observe(tab_helper);

  // Trigger model execution while still eligible, then record a cue shown in
  // another tab before the response returns so the post-model-execution cap
  // check rejects with `kNotEnoughPageLoadsSinceLastCue`.
  OnPageClassified(tab_helper, url,
                   {{page_content_annotations::CategoryType::kShopping, 0.9f}});
  ContextualCueingCapTrackerService* cap_service =
      ContextualCueingCapTrackerServiceFactory::GetForProfile(profile_.get());
  cap_service->RecordCueShown(
      GURL("https://other.com/page"),
      page_content_annotations::CategoryType::kShopping);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.cue_call_count_ == 1; }));

  histogram_tester.ExpectUniqueSample(
      kContextualCueingDecisionHistogram,
      ContextualCueingDecision::kNotEnoughPageLoadsSinceLastCue, 1);

  using UkmEntry = ukm::builders::ContextualCueing_CueShown;
  auto entries = ukm_recorder_.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->source_id, source_id);
  ukm_recorder_.ExpectEntryMetric(
      entries[0], UkmEntry::kProactiveCueDecisionName,
      static_cast<int64_t>(
          ContextualCueingDecision::kNotEnoughPageLoadsSinceLastCue));
}

// Tests that explicit user interactions (click, direct dismiss, edit prompt,
// settings, and settings-sheet dismiss) emit `ContextualCueing.CueInteraction`
// with the expected enum value and exponentially bucketed
// `ProactiveCueShownDurationMs`, while passive timeout (`RecordCueTimedOut()`)
// emits nothing.
TEST_F(ContextualCueingTabHelperUkmTest,
       CueInteractionsRecordToUkmAndTimeoutDoesNot) {
  base::test::ScopedFeatureList scoped_feature_list;
  InitFeatureListWithExtraParams(
      scoped_feature_list,
      {{kGeminiContextualSuggestionsCuesIgnoreThresholdsParam, "true"}});

  const GURL url("https://example.com/product/interactions");
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());
  const ukm::SourceId source_id = CommitUkmNavigation(url);

  using InteractionEntry = ukm::builders::ContextualCueing_CueInteraction;

  // Click after 1234ms.
  ASSERT_TRUE(BeginTestCuePresentation(tab_helper));
  task_environment_.FastForwardBy(base::Milliseconds(1234));
  tab_helper->RecordCueClicked();

  // Explicit dismiss after 2500ms.
  ASSERT_TRUE(BeginTestCuePresentation(tab_helper));
  task_environment_.FastForwardBy(base::Milliseconds(2500));
  tab_helper->RecordCueDismissed();

  // Edit prompt via settings sheet after 3700ms.
  ASSERT_TRUE(BeginTestCuePresentation(tab_helper));
  tab_helper->RecordCueSettingsSheetOpened();
  task_environment_.FastForwardBy(base::Milliseconds(3700));
  tab_helper->RecordCueEditPrompt();

  // Manage suggestions via settings sheet after 4100ms.
  ASSERT_TRUE(BeginTestCuePresentation(tab_helper));
  tab_helper->RecordCueSettingsSheetOpened();
  task_environment_.FastForwardBy(base::Milliseconds(4100));
  tab_helper->RecordCueSuggestionsSettings();

  // Dismiss via settings sheet after 4600ms.
  ASSERT_TRUE(BeginTestCuePresentation(tab_helper));
  tab_helper->RecordCueSettingsSheetOpened();
  task_environment_.FastForwardBy(base::Milliseconds(4600));
  tab_helper->RecordCueSettingsSheetDismissed();

  // Passive timeout must not emit `ContextualCueing.CueInteraction`.
  ASSERT_TRUE(BeginTestCuePresentation(tab_helper));
  task_environment_.FastForwardBy(base::Milliseconds(5000));
  tab_helper->RecordCueTimedOut();

  auto entries = ukm_recorder_.GetEntriesByName(InteractionEntry::kEntryName);
  ASSERT_EQ(entries.size(), 5u);

  const std::array<std::pair<ContextualCueingInteraction, int64_t>, 5>
      expected = {{
          {ContextualCueingInteraction::kCueClicked, 1234},
          {ContextualCueingInteraction::kCueDismissed, 2500},
          {ContextualCueingInteraction::kCueEditPrompt, 3700},
          {ContextualCueingInteraction::kCueSuggestionsSettings, 4100},
          {ContextualCueingInteraction::kCueDismissed, 4600},
      }};
  for (size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(entries[i]->source_id, source_id);
    ukm_recorder_.ExpectEntryMetric(
        entries[i], InteractionEntry::kProactiveCueInteractionName,
        static_cast<int64_t>(expected[i].first));
    ukm_recorder_.ExpectEntryMetric(
        entries[i], InteractionEntry::kProactiveCueShownDurationMsName,
        ukm::GetExponentialBucketMinForUserTiming(expected[i].second));
  }
}

// Tests that no UKM events are emitted when History Sync is off, the user is
// signed out, or the profile is off-the-record, while UMA still records the
// underlying decisions.
TEST_F(ContextualCueingTabHelperUkmTest,
       NoUkmRecordedWhenHistorySyncOffSignedOutOrOtr) {
  base::test::ScopedFeatureList scoped_feature_list;
  InitFeatureListWithExtraParams(
      scoped_feature_list,
      {{kGeminiContextualSuggestionsCuesIgnoreThresholdsParam, "true"},
       {kShowCuesToAllUsers.name, "true"}});

  base::HistogramTester histogram_tester;
  ContextualCueingTabHelper::CreateForWebState(web_state_.get());
  auto* tab_helper = ContextualCueingTabHelper::FromWebState(web_state_.get());

  // Signed in, but History Sync disabled.
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  sync_service->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, syncer::UserSelectableTypeSet());

  CommitUkmNavigation(GURL("https://example.com/product/no-history-sync"));
  ASSERT_TRUE(BeginTestCuePresentation(tab_helper));
  task_environment_.FastForwardBy(base::Seconds(1));
  tab_helper->RecordCueClicked();
  histogram_tester.ExpectBucketCount(kContextualCueingDecisionHistogram,
                                     ContextualCueingDecision::kSuccess, 1);

  // Signed out (all-users tier).
  sync_service->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/true, syncer::UserSelectableTypeSet::All());
  signin::ClearPrimaryAccount(
      IdentityManagerFactory::GetForProfile(profile_.get()));

  const GURL url2("https://example.com/product/signed-out");
  CommitUkmNavigation(url2);
  optimization_guide::proto::ContextualCueingResponse empty_response;
  fake_opt_guide_service_->SetResponse(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing,
      empty_response, "optimization_guide.proto.ContextualCueingResponse");
  ASSERT_TRUE(ClassifyAndWaitForCueResponse(tab_helper, url2));
  histogram_tester.ExpectBucketCount(kContextualCueingDecisionHistogram,
                                     ContextualCueingDecision::kNoCues, 1);

  // Off-the-record profile.
  ProfileIOS* otr_profile = profile_->GetOffTheRecordProfile();
  ASSERT_TRUE(otr_profile);
  web::FakeWebState otr_web_state;
  otr_web_state.SetBrowserState(otr_profile);
  ukm::InitializeSourceUrlRecorderForWebState(&otr_web_state);
  ContextualCueingTabHelper::CreateForWebState(&otr_web_state);
  auto* otr_tab_helper =
      ContextualCueingTabHelper::FromWebState(&otr_web_state);
  CommitUkmNavigation(&otr_web_state, GURL("https://example.com/product/otr"));
  ASSERT_TRUE(BeginTestCuePresentation(otr_tab_helper));
  task_environment_.FastForwardBy(base::Seconds(1));
  otr_tab_helper->RecordCueClicked();
  histogram_tester.ExpectBucketCount(kContextualCueingDecisionHistogram,
                                     ContextualCueingDecision::kSuccess, 2);

  EXPECT_TRUE(ukm_recorder_
                  .GetEntriesByName(
                      ukm::builders::ContextualCueing_CueShown::kEntryName)
                  .empty());
  EXPECT_TRUE(
      ukm_recorder_
          .GetEntriesByName(
              ukm::builders::ContextualCueing_CueInteraction::kEntryName)
          .empty());
}

}  // namespace contextual_cueing
