// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/context_hub_service.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/power_monitor_test.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/context_hub/auto_todos/auto_todo_entry.h"
#include "chrome/browser/context_hub/auto_todos/in_memory_auto_todos_store.h"
#include "chrome/browser/context_hub/features.h"
#include "chrome/browser/context_hub/memory_bank/database_memory_bank.h"
#include "chrome/browser/context_hub/memory_bank/in_memory_memory_bank.h"
#include "chrome/browser/context_hub/memory_bank/memory_bank_entry.h"
#include "chrome/browser/context_hub/prefs.h"
#include "chrome/browser/context_hub/project_resume/in_memory_project_resume_store.h"
#include "chrome/browser/context_hub/project_resume/project_resume_fetcher.h"
#include "chrome/browser/context_hub/storage/context_hub_backend.h"
#include "chrome/browser/context_hub/storage/context_hub_backend_impl.h"
#include "chrome/browser/context_hub/tab_group_store/in_memory_tab_group_store.h"
#include "chrome/browser/context_hub/test/test_image_caption_model_broker.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_tab_visit_tracker.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-features.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/testing_profile.h"
#include "components/image_fetcher/core/mock_image_fetcher.h"
#include "components/image_fetcher/core/request_metadata.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/core/model_execution/test/mock_remote_model_executor.h"
#include "components/optimization_guide/core/model_quality/model_quality_log_entry.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/features/context_hub.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "components/page_content_annotations/content/mock_page_content_services.h"
#include "components/page_content_annotations/core/page_content_extraction_types.h"
#include "components/passage_embeddings/core/passage_embeddings_test_util.h"
#include "components/passage_embeddings/core/passage_embeddings_types.h"
#include "components/personal_context/core/context_memory_error.h"
#include "components/personal_context/core/mock_personal_context_service.h"
#include "components/personal_context/proto/features/auto_todos.pb.h"
#include "components/personal_context/proto/features/project_resume.pb.h"
#include "components/personal_context/proto/features/smart_search.pb.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/saved_tab_groups/test_support/fake_tab_group_sync_service.h"
#include "components/saved_tab_groups/test_support/saved_tab_group_test_utils.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/tab_list/tab_removed_reason.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#endif

namespace context_hub {

namespace {

using ::base::test::RunOnceCallback;
using ::testing::_;
using ::testing::AllOf;
using ::testing::AnyNumber;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::FieldsAre;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

class MockServiceObserver : public ContextHubService::Observer {
 public:
  MockServiceObserver() = default;
  MockServiceObserver(const MockServiceObserver&) = delete;
  MockServiceObserver& operator=(const MockServiceObserver&) = delete;
  ~MockServiceObserver() override = default;

  MOCK_METHOD(void,
              OnAutoTodosChanged,
              (base::span<const AutoTodoEntry>),
              (override));
  MOCK_METHOD(void,
              OnFirstPartyAutoTodosGenerationStateChanged,
              (bool),
              (override));
  MOCK_METHOD(void,
              OnThirdPartyAutoTodosGenerationStateChanged,
              (bool),
              (override));
  MOCK_METHOD(void,
              OnMemoryBankEntryAdded,
              (const MemoryBankEntry&),
              (override));
  MOCK_METHOD(void,
              OnMemoryBankEntryUpdated,
              (int64_t,
               const std::vector<std::string>&,
               const std::optional<std::string>&,
               const std::optional<std::string>&),
              (override));
  MOCK_METHOD(void,
              OnMemoryBankEntriesDeleted,
              (const std::vector<int64_t>&),
              (override));
  MOCK_METHOD(void,
              OnAutoTabGroupsPreferencesChanged,
              (const std::string&,
               browser::context_hub::mojom::PreferencesChangeSource),
              (override));
};

class MockPageContentExtractionService
    : public page_content_annotations::MockPageContentExtractionService {
 public:
  MockPageContentExtractionService() = default;
  ~MockPageContentExtractionService() override = default;

  MOCK_METHOD(void,
              GetExtractedPageContentAndEligibilityForPageAsync,
              (content::Page&,
               page_content_annotations::PageContentExtractionService::
                   GetExtractedPageContentAndEligibilityCallback,
               bool),
              (override));
};

optimization_guide::OptimizationGuideModelExecutionResult
WrapContextHubResponse(
    const optimization_guide::proto::ContextHubResponse& response) {
  return optimization_guide::OptimizationGuideModelExecutionResult(
      base::ok(optimization_guide::AnyWrapProto(response)),
      /*execution_info=*/nullptr);
}

optimization_guide::proto::ContextHubResponse CreateTodoResponse(
    std::string_view todo_title,
    optimization_guide::proto::BrowserBasedTodosResponse::GroupType
        group_type) {
  optimization_guide::proto::ContextHubResponse response;
  optimization_guide::proto::BrowserBasedTodosResponse* todo_response =
      response.mutable_browser_based_todos_response();
  todo_response->set_todo_title(todo_title);
  todo_response->set_group_type(group_type);
  return response;
}

optimization_guide::proto::ContextHubResponse CreateChatResponse(
    std::string_view text_response,
    base::span<const int32_t> cited_entry_indices = {}) {
  optimization_guide::proto::ContextHubResponse response;
  optimization_guide::proto::MemoryBankChatResponse* chat_response =
      response.mutable_memory_bank_chat_response();
  chat_response->set_text_response(text_response);
  chat_response->mutable_cited_entry_indices()->Add(cited_entry_indices.begin(),
                                                    cited_entry_indices.end());
  return response;
}

optimization_guide::proto::TabGroupMinimal CreateMinimalTabGroup(
    std::string_view label,
    base::span<const int64_t> tab_ids) {
  optimization_guide::proto::TabGroupMinimal group;
  group.set_label(label);
  group.mutable_tab_ids()->Add(tab_ids.begin(), tab_ids.end());
  return group;
}

optimization_guide::proto::ContextHubResponse CreateSingleGroupResponse(
    std::string_view label,
    base::span<const int64_t> tab_ids) {
  optimization_guide::proto::ContextHubResponse response;
  *response.mutable_group_response()->add_minimal_tab_groups() =
      CreateMinimalTabGroup(label, tab_ids);
  return response;
}

const optimization_guide::proto::ContextHubRequest* AsContextHubRequest(
    const google::protobuf::MessageLite& metadata) {
  EXPECT_EQ(metadata.GetTypeName(),
            optimization_guide::proto::ContextHubRequest::default_instance()
                .GetTypeName());
  if (metadata.GetTypeName() !=
      optimization_guide::proto::ContextHubRequest::default_instance()
          .GetTypeName()) {
    return nullptr;
  }
  return static_cast<const optimization_guide::proto::ContextHubRequest*>(
      &metadata);
}

void PostModelExecutionResult(
    optimization_guide::OptimizationGuideModelExecutionResultCallback callback,
    optimization_guide::OptimizationGuideModelExecutionResult result) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), std::move(result),
                                /*log_entry=*/nullptr));
}

class ContextHubServiceTest : public testing::Test {
 public:
  ContextHubServiceTest()
      : service_(&profile_,
                 identity_test_environment_.identity_manager(),
                 &mock_personal_context_service_,
                 &mock_remote_model_executor_,
                 &fake_tab_group_sync_service_,
                 &mock_page_content_extraction_service_,
                 /*embedder=*/nullptr,
                 /*embedder_metadata_provider=*/nullptr,
                 std::make_unique<InMemoryMemoryBank>(),
                 std::make_unique<InMemoryTabGroupStore>(),
                 /*context_hub_backend=*/nullptr,
                 std::make_unique<InMemoryAutoTodosStore>(),
                 /*model_broker_client=*/nullptr) {
    // Advance mock clock past Unix epoch so that relative timestamps (e.g.
    // `base::Time::Now() - base::Hours(3)`) are positive regardless of host
    // uptime.
    task_environment_.AdvanceClock(base::Days(100));

    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {
            browser::context_hub::mojom::kAutoTodos,
            browser::context_hub::mojom::kAutoTabGroups,
        },
        /*disabled_features=*/{});

    ON_CALL(mock_remote_model_executor_, ExecuteModel)
        .WillByDefault(
            [](optimization_guide::ModelBasedCapabilityKey,
               const google::protobuf::MessageLite&,
               const optimization_guide::ModelExecutionOptions&,
               optimization_guide::OptimizationGuideModelExecutionResultCallback
                   callback) {
              PostModelExecutionResult(
                  std::move(callback),
                  WrapContextHubResponse(CreateTodoResponse(
                      "Todo title",
                      optimization_guide::proto::BrowserBasedTodosResponse::
                          GROUP_TYPE_READING_LIST)));
            });
  }
  ~ContextHubServiceTest() override = default;

 protected:
  std::unique_ptr<content::WebContents> CreateEligibleTab(
      const GURL& url = GURL("https://example.com"),
      base::TimeDelta inactive_time = base::Hours(3),
      bool is_visible = false) {
    auto web_contents =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    sessions::SessionTabHelper::CreateForWebContents(
        web_contents.get(), sessions::SessionTabHelper::DelegateLookup());
    content::WebContentsTester::For(web_contents.get())->NavigateAndCommit(url);
    content::WebContentsTester::For(web_contents.get())
        ->SetLastActiveTime(base::Time::Now() - inactive_time);
    if (is_visible) {
      web_contents->WasShown();
    } else {
      web_contents->WasHidden();
    }
    return web_contents;
  }

  void MockPageContentExtraction(content::WebContents* web_contents,
                                 const std::string& title = "Page Title") {
    scoped_refptr<page_content_annotations::RefCountedAnnotatedPageContent>
        apc = base::MakeRefCounted<
            page_content_annotations::RefCountedAnnotatedPageContent>();
    apc->data.mutable_main_frame_data()->set_title(title);
    page_content_annotations::ExtractedPageContentResult extracted_result(
        std::move(apc), base::Time::Now(),
        /*is_eligible_for_server_upload=*/true,
        /*screenshot_data=*/{});
    EXPECT_CALL(mock_page_content_extraction_service_,
                GetExtractedPageContentAndEligibilityForPageAsync(
                    testing::Ref(web_contents->GetPrimaryPage()), _, true))
        .WillOnce(RunOnceCallback<1>(std::move(extracted_result)));
  }

  std::unique_ptr<content::WebContents> CreateEligibleTabWithMockExtraction(
      const GURL& url = GURL("https://example.com"),
      const std::string& title = "Page Title") {
    auto web_contents = CreateEligibleTab(url);
    MockPageContentExtraction(web_contents.get(), title);
    return web_contents;
  }

  // Sets an expectation for a single `kContextHub` model execution call,
  // verifies the request proto type, optionally copies the request into
  // `captured_request` (which must outlive the `ExecuteModel()` call if
  // non-null), and posts `result` asynchronously to match real network
  // completion and avoid synchronous re-entrancy in batch queues.
  void ExpectModelExecution(
      optimization_guide::OptimizationGuideModelExecutionResult result,
      optimization_guide::proto::ContextHubRequest* captured_request =
          nullptr) {
    EXPECT_CALL(
        mock_remote_model_executor_,
        ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kContextHub,
                     _, _, _))
        .WillOnce([result = std::move(result), captured_request](
                      optimization_guide::ModelBasedCapabilityKey,
                      const google::protobuf::MessageLite& metadata,
                      const optimization_guide::ModelExecutionOptions&,
                      optimization_guide::
                          OptimizationGuideModelExecutionResultCallback
                              callback) mutable {
          const auto* request = AsContextHubRequest(metadata);
          if (captured_request && request) {
            *captured_request = *request;
          }
          PostModelExecutionResult(std::move(callback), std::move(result));
        })
        .RetiresOnSaturation();
  }

  void ExpectModelExecution(
      const optimization_guide::proto::ContextHubResponse& response,
      optimization_guide::proto::ContextHubRequest* captured_request =
          nullptr) {
    ExpectModelExecution(WrapContextHubResponse(response), captured_request);
  }

  // Simulates a model execution response whose `proto::Any` payload is empty
  // and fails response parsing.
  void ExpectEmptyModelExecutionResult() {
    ExpectModelExecution(
        optimization_guide::OptimizationGuideModelExecutionResult());
  }

  void ExpectModelExecutionError(
      optimization_guide::OptimizationGuideModelExecutionError::
          ModelExecutionError error) {
    ExpectModelExecution(
        optimization_guide::OptimizationGuideModelExecutionResult(
            base::unexpected(
                optimization_guide::OptimizationGuideModelExecutionError::
                    FromModelExecutionError(error)),
            /*execution_info=*/nullptr));
  }

  // Creates a 1x solid-color image of `width` x `height` pixels.
  static gfx::Image CreateTestImage(int width, int height, SkColor color) {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(width, height);
    bitmap.eraseColor(color);
    return gfx::Image::CreateFrom1xBitmap(bitmap);
  }

  // Builds a TopicFeedback for `topic_id` with every field populated.
  static browser::context_hub::mojom::TopicFeedbackPtr MakeTopicFeedback(
      const std::string& topic_id) {
    using browser::context_hub::mojom::TopicDefectCategory;
    const base::Time now = base::Time::Now();

    auto feedback = browser::context_hub::mojom::TopicFeedback::New();
    feedback->id = topic_id;
    feedback->snapshot = browser::context_hub::mojom::TopicSnapshot::New(
        "Topic title", "🔵", "Topic overview.",
        std::vector<base::Time>{now - base::Hours(2), now - base::Hours(1)},
        now);
    feedback->rating = browser::context_hub::mojom::TopicRating::kDisliked;
    feedback->defects = {TopicDefectCategory::kTooBroad,
                         TopicDefectCategory::kOther};
    feedback->comment = "Feedback comment.";
    feedback->query_feedbacks.push_back(
        browser::context_hub::mojom::TopicQueryFeedback::New(0, "Query one",
                                                             true));
    feedback->query_feedbacks.push_back(
        browser::context_hub::mojom::TopicQueryFeedback::New(2, "Query two",
                                                             false));
    feedback->rejected_visits = {now - base::Hours(1)};
    feedback->duplicate_of =
        browser::context_hub::mojom::DuplicateTopicSnapshot::New(
            "topic_dup", "Duplicate title",
            std::vector<base::Time>{now - base::Days(1)});
    return feedback;
  }

  // Creates a new service on `profile_`, as happens on browser startup.
  std::unique_ptr<ContextHubService> CreateFreshService() {
    return std::make_unique<ContextHubService>(
        &profile_, identity_test_environment_.identity_manager(),
        &mock_personal_context_service_, &mock_remote_model_executor_,
        &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
        /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
        std::make_unique<InMemoryMemoryBank>(),
        std::make_unique<InMemoryTabGroupStore>(),
        /*context_hub_backend=*/nullptr,
        /*auto_todos_store=*/nullptr,
        /*model_broker_client=*/nullptr);
  }

  const base::DictValue& GetTopicFeedbackPref() const {
    return profile_.GetPrefs()->GetDict(
        prefs::kContextHubTopicsFishfoodFeedback);
  }

  // Backs the service with a real TemplateURLService so Search History
  // references can be given a search URL. The prepopulated default search
  // provider is Google. Only tests that parse search_query references need
  // this; without it the service sees no TemplateURLService and drops them.
  void SetUpTemplateURLService() {
    TemplateURLServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        &profile_,
        base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
    search_test_utils::WaitForTemplateURLServiceToLoad(template_url_service());
  }

  TemplateURLService* template_url_service() {
    return TemplateURLServiceFactory::GetForProfile(&profile_);
  }

  // Returns the URL the default search provider generates for `query`.
  GURL ExpectedSearchUrl(std::string_view query) {
    return template_url_service()
        ->GetDefaultSearchProvider()
        ->GenerateSearchURL(template_url_service()->search_terms_data(),
                            base::UTF8ToUTF16(query));
  }

  // Makes a non-Google engine the user-selected default search provider.
  void SetNonGoogleDefaultSearchProvider() {
    TemplateURLData data;
    data.SetShortName(u"Bing");
    data.SetKeyword(u"bing.com");
    data.SetURL("https://www.bing.com/search?q={searchTerms}");
    TemplateURL* turl =
        template_url_service()->Add(std::make_unique<TemplateURL>(data));
    template_url_service()->SetUserSelectedDefaultSearchProvider(turl);
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  signin::IdentityTestEnvironment identity_test_environment_;
  personal_context::MockPersonalContextService mock_personal_context_service_;
  optimization_guide::MockRemoteModelExecutor mock_remote_model_executor_;
  tab_groups::FakeTabGroupSyncService fake_tab_group_sync_service_;
  MockPageContentExtractionService mock_page_content_extraction_service_;
  ContextHubService service_;
};

TEST_F(ContextHubServiceTest, GenerateFirstPartyAutoTodos_ServiceSuccess) {
  // No previous generation time.
  EXPECT_TRUE(service_.GetFirstPartyGenerationMetadata()
                  .last_generation_time.is_null());

  personal_context::proto::AutoTodosResponse expected_response;
  auto* todo = expected_response.add_todos();
  todo->set_title("Test Todo");
  todo->set_description("Test Description");

  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  EXPECT_CALL(observer, OnFirstPartyAutoTodosGenerationStateChanged(true));
  // Notification after adding the todos.
  EXPECT_CALL(observer,
              OnAutoTodosChanged(ElementsAre(AllOf(
                  Field(&AutoTodoEntry::id, "todo_1"),
                  Field(&AutoTodoEntry::title, "Test Todo"),
                  Field(&AutoTodoEntry::description, "Test Description")))));
  EXPECT_CALL(observer, OnFirstPartyAutoTodosGenerationStateChanged(false));

  base::test::TestFuture<bool> future;
  service_.GenerateFirstPartyAutoTodos(future.GetCallback());

  EXPECT_TRUE(future.Get());
  EXPECT_EQ(service_.GetFirstPartyGenerationMetadata().last_generation_time,
            base::Time::Now());
  EXPECT_FALSE(service_.GetFirstPartyGenerationMetadata().has_error);
}

TEST_F(ContextHubServiceTest,
       TimerTriggerDeletesExpiredTodosEvenWhenNotSignedIn) {
  AutoTodoEntry valid_todo;
  valid_todo.id = "todo_1";
  valid_todo.title = "Valid Todo";
  base::test::TestFuture<bool> add_future;
  service_.UpdateAutoTodo(std::move(valid_todo), add_future.GetCallback());
  EXPECT_TRUE(add_future.Get());

  // Fast forward close to expiration (29 days).
  task_environment_.FastForwardBy(base::Days(29));

  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  // Crossing expiration threshold and triggering the daily background timer
  // should delete the expired item and notify observers.
  EXPECT_CALL(observer, OnAutoTodosChanged(IsEmpty()));
  task_environment_.FastForwardBy(base::Days(2));

  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service_.GetAutoTodos(get_future.GetCallback());
  EXPECT_TRUE(get_future.Get().empty());
}

TEST_F(ContextHubServiceTest,
       GenerateFirstPartyAutoTodos_ConcurrentRequestsQueueAndResolve) {
  personal_context::proto::AutoTodosResponse expected_response;
  auto* todo = expected_response.add_todos();
  todo->set_title("Test Todo");
  todo->set_description("Test Description");

  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  personal_context::FetchContextCallback captured_callback;
  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(testing::WithArg<3>(
          [&](personal_context::FetchContextCallback callback) {
            captured_callback = std::move(callback);
          }));

  base::test::TestFuture<bool> future1;
  base::test::TestFuture<bool> future2;

  // First request starts the fetch.
  service_.GenerateFirstPartyAutoTodos(future1.GetCallback());
  EXPECT_TRUE(service_.IsGeneratingFirstPartyAutoTodos());

  // Second request arrives while first is in-flight. It should queue and not
  // send duplicate fetch.
  service_.GenerateFirstPartyAutoTodos(future2.GetCallback());

  // Complete the backend fetch.
  ASSERT_TRUE(captured_callback);
  std::move(captured_callback)
      .Run(personal_context::FetchContextResult(
          base::ok(std::move(any_response))));

  // Both callers receive success.
  EXPECT_TRUE(future1.Get());
  EXPECT_TRUE(future2.Get());
  EXPECT_FALSE(service_.IsGeneratingFirstPartyAutoTodos());
}

TEST_F(ContextHubServiceTest,
       GenerateFirstPartyAutoTodos_UpdatesExistingTodoWithId) {
  // Add an existing first-party todo to the cache.
  AutoTodoEntry first_party_entry;
  first_party_entry.id = "todo_1";
  first_party_entry.title = "Existing First Party Todo";
  first_party_entry.description = "Existing Description";
  first_party_entry.importance_score = 0.85f;
  first_party_entry.status = AutoTodoEntry::Status::kCompleted;
  first_party_entry.data =
      FirstPartyData{.source_references = {GmailReference{
                         .url = GURL("https://mail.google.com/123"),
                         .subject = "Test Subject"}},
                     .actionable_url = GURL("https://example.com/action")};

  base::test::TestFuture<bool> add_fp_future;
  service_.UpdateAutoTodo(std::move(first_party_entry),
                          add_fp_future.GetCallback());
  EXPECT_TRUE(add_fp_future.Get());

  // Add an existing third-party tab todo to verify it is filtered out from the
  // request, but preserved in the cache.
  AutoTodoEntry third_party_entry;
  third_party_entry.id = "todo_2";
  third_party_entry.title = "Tab Todo";
  third_party_entry.data = ThirdPartyData{.tab_id = 42};

  base::test::TestFuture<bool> add_tp_future;
  service_.UpdateAutoTodo(std::move(third_party_entry),
                          add_tp_future.GetCallback());
  EXPECT_TRUE(add_tp_future.Get());

  // Prepare a mock response returning todo_1 with its existing metadata
  // preserved with the addition of a second source reference.
  personal_context::proto::AutoTodosResponse expected_response;
  auto* todo = expected_response.add_todos();
  todo->set_id("todo_1");
  todo->set_title("Existing First Party Todo");
  todo->set_description("Existing Description");
  todo->set_importance_score(0.85f);
  todo->set_actionable_url("https://example.com/action");
  personal_context::proto::GmailReference* ref1 =
      todo->add_source_references()->mutable_gmail();
  ref1->set_message_url("https://mail.google.com/123");
  ref1->set_subject("Test Subject");
  personal_context::proto::GmailReference* ref2 =
      todo->add_source_references()->mutable_gmail();
  ref2->set_message_url("https://mail.google.com/456");
  ref2->set_subject("Additional Subject");

  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  // Verify that the request correctly populates existing first-party todos with
  // all their fields, and excludes third-party todos.
  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(
          [&](personal_context::proto::ContextMemoryFeature feature,
              const google::protobuf::MessageLite& request_metadata,
              const personal_context::ContextMemoryRequestOptions& options,
              personal_context::FetchContextCallback callback) {
            const auto& auto_todos_request =
                static_cast<const personal_context::proto::AutoTodosRequest&>(
                    request_metadata);
            EXPECT_EQ(auto_todos_request.existing_todos_size(), 1);
            if (auto_todos_request.existing_todos_size() == 1) {
              const auto& existing = auto_todos_request.existing_todos(0);
              EXPECT_EQ(existing.id(), "todo_1");
              EXPECT_EQ(existing.title(), "Existing First Party Todo");
              EXPECT_EQ(existing.description(), "Existing Description");
              EXPECT_FLOAT_EQ(existing.importance_score(), 0.85f);
              EXPECT_EQ(
                  existing.status(),
                  personal_context::proto::AutoTodoItem::STATUS_COMPLETED);
              EXPECT_EQ(existing.actionable_url(),
                        "https://example.com/action");
              EXPECT_EQ(existing.source_references_size(), 1);
              if (existing.source_references_size() == 1) {
                EXPECT_EQ(existing.source_references(0).gmail().message_url(),
                          "https://mail.google.com/123");
                EXPECT_EQ(existing.source_references(0).gmail().subject(),
                          "Test Subject");
              }
            }
            std::move(callback).Run(personal_context::FetchContextResult(
                base::ok(std::move(any_response))));
          });

  // Set up observers to verify generation state changes and updated todo list.
  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  EXPECT_CALL(observer, OnFirstPartyAutoTodosGenerationStateChanged(true));
  EXPECT_CALL(
      observer,
      OnAutoTodosChanged(UnorderedElementsAre(
          AllOf(Field(&AutoTodoEntry::id, "todo_1"),
                Field(&AutoTodoEntry::title, "Existing First Party Todo"),
                Field(&AutoTodoEntry::description, "Existing Description"),
                Field(&AutoTodoEntry::importance_score, 0.85f)),
          AllOf(Field(&AutoTodoEntry::id, "todo_2"),
                Field(&AutoTodoEntry::title, "Tab Todo")))));
  EXPECT_CALL(observer, OnFirstPartyAutoTodosGenerationStateChanged(false));

  // Trigger generation and verify completion.
  base::test::TestFuture<bool> future;
  service_.GenerateFirstPartyAutoTodos(future.GetCallback());
  EXPECT_TRUE(future.Get());
  EXPECT_EQ(service_.GetFirstPartyGenerationMetadata().last_generation_time,
            base::Time::Now());

  // Verify the cache contains both the updated 1p todo (including the
  // updated source references) and unchanged 3p todo.
  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service_.GetAutoTodos(get_future.GetCallback());
  auto items = get_future.Get();
  ASSERT_EQ(items.size(), 2u);

  EXPECT_EQ(items[0].id, "todo_1");
  EXPECT_EQ(items[0].title, "Existing First Party Todo");
  EXPECT_EQ(items[0].description, "Existing Description");
  EXPECT_FLOAT_EQ(items[0].importance_score, 0.85f);
  ASSERT_TRUE(items[0].is_first_party());
  const auto* fp_data = std::get_if<FirstPartyData>(&items[0].data);
  ASSERT_TRUE(fp_data);
  EXPECT_EQ(fp_data->actionable_url, GURL("https://example.com/action"));
  ASSERT_EQ(fp_data->source_references.size(), 2u);
  ASSERT_TRUE(
      std::holds_alternative<GmailReference>(fp_data->source_references[0]));
  EXPECT_EQ(std::get<GmailReference>(fp_data->source_references[0]).url,
            GURL("https://mail.google.com/123"));
  EXPECT_EQ(std::get<GmailReference>(fp_data->source_references[0]).subject,
            "Test Subject");
  ASSERT_TRUE(
      std::holds_alternative<GmailReference>(fp_data->source_references[1]));
  EXPECT_EQ(std::get<GmailReference>(fp_data->source_references[1]).url,
            GURL("https://mail.google.com/456"));
  EXPECT_EQ(std::get<GmailReference>(fp_data->source_references[1]).subject,
            "Additional Subject");
}

TEST_F(ContextHubServiceTest,
       GenerateFirstPartyAutoTodos_ChromeHistoryReferences) {
  const base::Time visit_time =
      base::Time::FromSecondsSinceUnixEpoch(1700000000) +
      base::Nanoseconds(500000000);

  // Add an existing first-party Chrome History todo to the cache.
  AutoTodoEntry existing_history_entry;
  existing_history_entry.id = "todo_history_1";
  existing_history_entry.title = "Existing History Todo";
  existing_history_entry.description = "History Description";
  existing_history_entry.importance_score = 0.75f;
  existing_history_entry.status = AutoTodoEntry::Status::kActive;
  existing_history_entry.data = FirstPartyData{
      .source_references = {
          ChromeHistoryEntry{
              .url = GURL("https://example.com/history1"),
              .title = "History Page 1",
              .visit_timestamp = visit_time,
          },
          ChromeHistoryEntry{
              .url = GURL("https://example.com/history_pre_epoch"),
              .title = "Corrupted Pre-Epoch Page",
              .visit_timestamp = base::Time::UnixEpoch() - base::Seconds(10),
          },
      }};

  base::test::TestFuture<bool> add_future;
  service_.UpdateAutoTodo(std::move(existing_history_entry),
                          add_future.GetCallback());
  EXPECT_TRUE(add_future.Get());

  // Prepare a mock response.
  personal_context::proto::AutoTodosResponse expected_response;
  personal_context::proto::AutoTodoItem* todo = expected_response.add_todos();
  todo->set_id("todo_history_1");
  todo->set_title("Existing History Todo");
  todo->set_description("History Description");
  todo->set_importance_score(0.75f);
  personal_context::proto::ChromeHistoryEntry* ref1 =
      todo->add_source_references()->mutable_chrome_history_entry();
  ref1->set_url("https://example.com/history1");
  ref1->set_title("History Page 1");
  ref1->mutable_visit_timestamp()->set_seconds(1700000000);
  ref1->mutable_visit_timestamp()->set_nanos(500000000);
  personal_context::proto::ChromeHistoryEntry* ref2 =
      todo->add_source_references()->mutable_chrome_history_entry();
  ref2->set_url("https://example.com/history2");
  ref2->set_title("History Page 2");

  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(
          [&](personal_context::proto::ContextMemoryFeature feature,
              const google::protobuf::MessageLite& request_metadata,
              const personal_context::ContextMemoryRequestOptions& options,
              personal_context::FetchContextCallback callback) {
            const auto& auto_todos_request =
                static_cast<const personal_context::proto::AutoTodosRequest&>(
                    request_metadata);
            ASSERT_EQ(auto_todos_request.existing_todos_size(), 1);
            const personal_context::proto::AutoTodoItem& existing =
                auto_todos_request.existing_todos(0);
            EXPECT_EQ(existing.id(), "todo_history_1");
            EXPECT_FALSE(existing.has_actionable_url());
            ASSERT_EQ(existing.source_references_size(), 2);
            ASSERT_TRUE(
                existing.source_references(0).has_chrome_history_entry());
            const personal_context::proto::ChromeHistoryEntry& history_ref =
                existing.source_references(0).chrome_history_entry();
            EXPECT_EQ(history_ref.url(), "https://example.com/history1");
            EXPECT_EQ(history_ref.title(), "History Page 1");
            EXPECT_EQ(history_ref.visit_timestamp().seconds(), 1700000000);
            EXPECT_EQ(history_ref.visit_timestamp().nanos(), 500000000);

            ASSERT_TRUE(
                existing.source_references(1).has_chrome_history_entry());
            const personal_context::proto::ChromeHistoryEntry&
                pre_epoch_history_ref =
                    existing.source_references(1).chrome_history_entry();
            EXPECT_EQ(pre_epoch_history_ref.url(),
                      "https://example.com/history_pre_epoch");
            EXPECT_EQ(pre_epoch_history_ref.title(),
                      "Corrupted Pre-Epoch Page");
            EXPECT_FALSE(pre_epoch_history_ref.has_visit_timestamp());

            std::move(callback).Run(personal_context::FetchContextResult(
                base::ok(std::move(any_response))));
          });

  base::test::TestFuture<bool> future;
  service_.GenerateFirstPartyAutoTodos(future.GetCallback());
  EXPECT_TRUE(future.Get());

  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service_.GetAutoTodos(get_future.GetCallback());
  const std::vector<AutoTodoEntry>& items = get_future.Get();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].id, "todo_history_1");
  EXPECT_TRUE(items[0].is_first_party());
  const auto* fp_data = std::get_if<FirstPartyData>(&items[0].data);
  ASSERT_TRUE(fp_data);
  EXPECT_FALSE(fp_data->actionable_url.has_value());
  ASSERT_EQ(fp_data->source_references.size(), 2u);
  ASSERT_TRUE(std::holds_alternative<ChromeHistoryEntry>(
      fp_data->source_references[0]));
  const auto& parsed_ref1 =
      std::get<ChromeHistoryEntry>(fp_data->source_references[0]);
  EXPECT_EQ(parsed_ref1.url, GURL("https://example.com/history1"));
  EXPECT_EQ(parsed_ref1.title, "History Page 1");
  EXPECT_EQ(parsed_ref1.visit_timestamp, visit_time);

  ASSERT_TRUE(std::holds_alternative<ChromeHistoryEntry>(
      fp_data->source_references[1]));
  const auto& parsed_ref2 =
      std::get<ChromeHistoryEntry>(fp_data->source_references[1]);
  EXPECT_EQ(parsed_ref2.url, GURL("https://example.com/history2"));
  EXPECT_EQ(parsed_ref2.title, "History Page 2");
  EXPECT_TRUE(parsed_ref2.visit_timestamp.is_null());
}

TEST_F(ContextHubServiceTest,
       GenerateFirstPartyAutoTodos_SearchQueryReferences) {
  SetUpTemplateURLService();
  const base::Time search_time =
      base::Time::FromSecondsSinceUnixEpoch(1700000000) +
      base::Nanoseconds(500000000);

  // Add an existing first-party Search History todo to the cache.
  AutoTodoEntry existing_search_entry{
      .id = "todo_search_1",
      .title = "Existing Search Todo",
      .description = "Search Description",
      .status = AutoTodoEntry::Status::kActive,
      .importance_score = 0.6f,
      .data = FirstPartyData{
          .source_references = {
              SearchQuery{
                  .query = "renew passport online",
                  .search_url =
                      GURL("https://www.google.com/search?q=renew+passport"),
                  .timestamp = search_time,
              },
              SearchQuery{
                  .query = "passport photo requirements",
                  .search_url =
                      GURL("https://www.google.com/search?q=passport+photo"),
                  .timestamp = base::Time::UnixEpoch() - base::Seconds(10),
              },
          }}};

  base::test::TestFuture<bool> add_future;
  service_.UpdateAutoTodo(std::move(existing_search_entry),
                          add_future.GetCallback());
  EXPECT_TRUE(add_future.Get());

  // Prepare a mock response.
  personal_context::proto::AutoTodosResponse expected_response;
  personal_context::proto::AutoTodoItem* todo = expected_response.add_todos();
  todo->set_id("todo_search_1");
  todo->set_title("Existing Search Todo");
  todo->set_description("Search Description");
  todo->set_importance_score(0.6f);
  personal_context::proto::SearchQuery* ref1 =
      todo->add_source_references()->mutable_search_query();
  ref1->set_query("renew passport online");
  ref1->mutable_timestamp()->set_seconds(1700000000);
  ref1->mutable_timestamp()->set_nanos(500000000);
  personal_context::proto::SearchQuery* ref2 =
      todo->add_source_references()->mutable_search_query();
  ref2->set_query("  passport renewal appointment  ");
  // Blank queries are dropped when parsing the response.
  todo->add_source_references()->mutable_search_query()->set_query("   ");

  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(
          [&](personal_context::proto::ContextMemoryFeature feature,
              const google::protobuf::MessageLite& request_metadata,
              const personal_context::ContextMemoryRequestOptions& options,
              personal_context::FetchContextCallback callback) {
            const auto& auto_todos_request =
                static_cast<const personal_context::proto::AutoTodosRequest&>(
                    request_metadata);
            ASSERT_EQ(auto_todos_request.existing_todos_size(), 1);
            const personal_context::proto::AutoTodoItem& existing =
                auto_todos_request.existing_todos(0);
            EXPECT_EQ(existing.id(), "todo_search_1");
            ASSERT_EQ(existing.source_references_size(), 2);
            ASSERT_TRUE(existing.source_references(0).has_search_query());
            const personal_context::proto::SearchQuery& search_ref =
                existing.source_references(0).search_query();
            EXPECT_EQ(search_ref.query(), "renew passport online");
            EXPECT_EQ(search_ref.timestamp().seconds(), 1700000000);
            EXPECT_EQ(search_ref.timestamp().nanos(), 500000000);

            ASSERT_TRUE(existing.source_references(1).has_search_query());
            const personal_context::proto::SearchQuery& pre_epoch_search_ref =
                existing.source_references(1).search_query();
            EXPECT_EQ(pre_epoch_search_ref.query(),
                      "passport photo requirements");
            EXPECT_FALSE(pre_epoch_search_ref.has_timestamp());

            std::move(callback).Run(personal_context::FetchContextResult(
                base::ok(std::move(any_response))));
          });

  base::test::TestFuture<bool> future;
  service_.GenerateFirstPartyAutoTodos(future.GetCallback());
  EXPECT_TRUE(future.Get());

  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service_.GetAutoTodos(get_future.GetCallback());
  const std::vector<AutoTodoEntry>& items = get_future.Get();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].id, "todo_search_1");
  EXPECT_TRUE(items[0].is_first_party());
  const auto* fp_data = std::get_if<FirstPartyData>(&items[0].data);
  ASSERT_TRUE(fp_data);
  // The blank query reference is dropped and the remaining query is trimmed.
  ASSERT_EQ(fp_data->source_references.size(), 2u);
  ASSERT_TRUE(
      std::holds_alternative<SearchQuery>(fp_data->source_references[0]));
  const auto& parsed_ref1 =
      std::get<SearchQuery>(fp_data->source_references[0]);
  EXPECT_EQ(parsed_ref1.query, "renew passport online");
  // The search URL is generated browser-side from the default search provider
  // rather than taken from the response.
  EXPECT_EQ(parsed_ref1.search_url, ExpectedSearchUrl("renew passport online"));
  EXPECT_EQ(parsed_ref1.search_url.host(), "www.google.com");
  EXPECT_EQ(parsed_ref1.timestamp, search_time);

  ASSERT_TRUE(
      std::holds_alternative<SearchQuery>(fp_data->source_references[1]));
  const auto& parsed_ref2 =
      std::get<SearchQuery>(fp_data->source_references[1]);
  EXPECT_EQ(parsed_ref2.query, "passport renewal appointment");
  EXPECT_EQ(parsed_ref2.search_url,
            ExpectedSearchUrl("passport renewal appointment"));
  EXPECT_TRUE(parsed_ref2.timestamp.is_null());
}

TEST_F(
    ContextHubServiceTest,
    GenerateFirstPartyAutoTodos_SearchQueryReferencesDroppedForNonGoogleDse) {
  SetUpTemplateURLService();
  SetNonGoogleDefaultSearchProvider();

  personal_context::proto::AutoTodosResponse expected_response;
  personal_context::proto::AutoTodoItem* todo = expected_response.add_todos();
  todo->set_id("todo_search_1");
  todo->set_title("Search Todo");
  todo->add_source_references()->mutable_search_query()->set_query(
      "renew passport online");
  personal_context::proto::ChromeHistoryEntry* history_ref =
      todo->add_source_references()->mutable_chrome_history_entry();
  history_ref->set_url("https://example.com/history");
  history_ref->set_title("History Page");

  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce([&](personal_context::proto::ContextMemoryFeature,
                    const google::protobuf::MessageLite&,
                    const personal_context::ContextMemoryRequestOptions&,
                    personal_context::FetchContextCallback callback) {
        std::move(callback).Run(personal_context::FetchContextResult(
            base::ok(std::move(any_response))));
      });

  base::test::TestFuture<bool> future;
  service_.GenerateFirstPartyAutoTodos(future.GetCallback());
  EXPECT_TRUE(future.Get());

  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service_.GetAutoTodos(get_future.GetCallback());
  const std::vector<AutoTodoEntry>& items = get_future.Get();
  ASSERT_EQ(items.size(), 1u);
  const auto* fp_data = std::get_if<FirstPartyData>(&items[0].data);
  ASSERT_TRUE(fp_data);
  // Search History references are only surfaced when Google is the default
  // search provider; other references are unaffected.
  ASSERT_EQ(fp_data->source_references.size(), 1u);
  EXPECT_TRUE(std::holds_alternative<ChromeHistoryEntry>(
      fp_data->source_references[0]));
}

TEST_F(ContextHubServiceTest,
       GenerateFirstPartyAutoTodos_AddsNewTodoWithoutId) {
  // Add an existing first-party todo to the cache (store will assign "todo_1"
  // and advance the auto-id counter).
  AutoTodoEntry first_party_entry;
  first_party_entry.title = "Existing First Party Todo";

  base::test::TestFuture<bool> add_fp_future;
  service_.UpdateAutoTodo(std::move(first_party_entry),
                          add_fp_future.GetCallback());
  EXPECT_TRUE(add_fp_future.Get());

  // Response returns a new todo without an ID.
  personal_context::proto::AutoTodosResponse expected_response;
  auto* todo = expected_response.add_todos();
  todo->set_title("New Auto Todo");
  todo->set_description("New Description");

  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  EXPECT_CALL(observer, OnFirstPartyAutoTodosGenerationStateChanged(true));
  EXPECT_CALL(
      observer,
      OnAutoTodosChanged(UnorderedElementsAre(
          AllOf(Field(&AutoTodoEntry::id, "todo_1"),
                Field(&AutoTodoEntry::title, "Existing First Party Todo")),
          AllOf(Field(&AutoTodoEntry::id, "todo_2"),
                Field(&AutoTodoEntry::title, "New Auto Todo"),
                Field(&AutoTodoEntry::description, "New Description")))));
  EXPECT_CALL(observer, OnFirstPartyAutoTodosGenerationStateChanged(false));

  base::test::TestFuture<bool> future;
  service_.GenerateFirstPartyAutoTodos(future.GetCallback());
  EXPECT_TRUE(future.Get());
  EXPECT_EQ(service_.GetFirstPartyGenerationMetadata().last_generation_time,
            base::Time::Now());

  // Verify that the new todo is in the cache, along with the existing todo.
  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service_.GetAutoTodos(get_future.GetCallback());
  auto items = get_future.Get();
  EXPECT_EQ(items.size(), 2u);
}

TEST_F(ContextHubServiceTest,
       GenerateFirstPartyAutoTodos_NonTransientServiceError) {
  personal_context::ContextMemoryError expected_error =
      personal_context::ContextMemoryError::FromExecutionError(
          personal_context::ContextMemoryError::ExecutionError::
              kPermissionDenied);

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(expected_error))));

  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  EXPECT_CALL(observer, OnFirstPartyAutoTodosGenerationStateChanged(true));
  EXPECT_CALL(observer, OnAutoTodosChanged(_)).Times(0);
  EXPECT_CALL(observer, OnFirstPartyAutoTodosGenerationStateChanged(false));

  base::test::TestFuture<bool> future;
  service_.GenerateFirstPartyAutoTodos(future.GetCallback());

  EXPECT_FALSE(future.Get());
  EXPECT_TRUE(service_.GetFirstPartyGenerationMetadata()
                  .last_generation_time.is_null());
  EXPECT_TRUE(service_.GetFirstPartyGenerationMetadata().has_error);
}

TEST_F(ContextHubServiceTest,
       GenerateFirstPartyAutoTodos_TransientError_RetriesAndSucceeds) {
  personal_context::ContextMemoryError transient_error =
      personal_context::ContextMemoryError::FromExecutionError(
          personal_context::ContextMemoryError::ExecutionError::
              kGenericFailure);

  personal_context::proto::AutoTodosResponse expected_response;
  auto* todo = expected_response.add_todos();
  todo->set_title("Retried Todo");

  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(transient_error))))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::ok(any_response))));

  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  EXPECT_CALL(observer, OnFirstPartyAutoTodosGenerationStateChanged(true));
  EXPECT_CALL(observer, OnAutoTodosChanged(_));
  EXPECT_CALL(observer, OnFirstPartyAutoTodosGenerationStateChanged(false));

  base::test::TestFuture<bool> future;
  service_.GenerateFirstPartyAutoTodos(future.GetCallback());

  // Still generating while waiting for retry timer.
  EXPECT_TRUE(service_.IsGeneratingFirstPartyAutoTodos());
  EXPECT_FALSE(future.IsReady());

  // Fast forward past the retry delay to trigger the retry.
  task_environment_.FastForwardBy(
      features::kFirstPartyAutoTodosRetryDelay.Get());

  EXPECT_TRUE(future.Get());
  EXPECT_FALSE(service_.GetFirstPartyGenerationMetadata()
                   .last_generation_time.is_null());
  EXPECT_FALSE(service_.GetFirstPartyGenerationMetadata().has_error);
}

TEST_F(ContextHubServiceTest,
       GenerateFirstPartyAutoTodos_TransientError_RetriesExhausted) {
  personal_context::ContextMemoryError transient_error =
      personal_context::ContextMemoryError::FromExecutionError(
          personal_context::ContextMemoryError::ExecutionError::
              kGenericFailure);

  // Initial attempt + 2 retries = 3 calls total.
  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(transient_error))))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(transient_error))))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::unexpected(transient_error))));

  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  EXPECT_CALL(observer, OnFirstPartyAutoTodosGenerationStateChanged(true));
  EXPECT_CALL(observer, OnAutoTodosChanged(_)).Times(0);
  EXPECT_CALL(observer, OnFirstPartyAutoTodosGenerationStateChanged(false));

  base::test::TestFuture<bool> future;
  service_.GenerateFirstPartyAutoTodos(future.GetCallback());

  const base::TimeDelta initial_delay =
      features::kFirstPartyAutoTodosRetryDelay.Get();

  // Fast forward just before the first retry delay: should not have triggered.
  task_environment_.FastForwardBy(initial_delay - base::Seconds(1));
  EXPECT_TRUE(service_.IsGeneratingFirstPartyAutoTodos());
  EXPECT_FALSE(future.IsReady());

  // Fast forward the remaining 1s: triggers retry 1.
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(service_.IsGeneratingFirstPartyAutoTodos());
  EXPECT_FALSE(future.IsReady());

  // Fast forward just before the second retry delay (2x initial delay):
  // should not have triggered retry 2 yet.
  task_environment_.FastForwardBy(initial_delay * 2 - base::Seconds(1));
  EXPECT_TRUE(service_.IsGeneratingFirstPartyAutoTodos());
  EXPECT_FALSE(future.IsReady());

  // Fast forward the remaining 1s: triggers retry 2 (retries exhausted).
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(future.Get());
  EXPECT_TRUE(service_.GetFirstPartyGenerationMetadata()
                  .last_generation_time.is_null());
  EXPECT_TRUE(service_.GetFirstPartyGenerationMetadata().has_error);
}

TEST_F(ContextHubServiceTest, GenerateFirstPartyAutoTodos_ParseError) {
  personal_context::proto::Any any_response;
  any_response.set_value("corrupted proto data");

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  EXPECT_CALL(observer, OnFirstPartyAutoTodosGenerationStateChanged(true));
  EXPECT_CALL(observer, OnAutoTodosChanged(_)).Times(0);
  EXPECT_CALL(observer, OnFirstPartyAutoTodosGenerationStateChanged(false));

  base::test::TestFuture<bool> future;
  service_.GenerateFirstPartyAutoTodos(future.GetCallback());

  EXPECT_FALSE(future.Get());
  EXPECT_TRUE(service_.GetFirstPartyGenerationMetadata()
                  .last_generation_time.is_null());
  EXPECT_TRUE(service_.GetFirstPartyGenerationMetadata().has_error);
}

TEST_F(ContextHubServiceTest, IsGeneratingStateAccessors) {
  EXPECT_FALSE(service_.IsGeneratingFirstPartyAutoTodos());

  personal_context::FetchContextCallback saved_fetch_callback;
  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce([&](personal_context::proto::ContextMemoryFeature,
                    const google::protobuf::MessageLite&,
                    const personal_context::ContextMemoryRequestOptions&,
                    personal_context::FetchContextCallback callback) {
        saved_fetch_callback = std::move(callback);
      });

  service_.GenerateFirstPartyAutoTodos(base::DoNothing());
  EXPECT_TRUE(service_.IsGeneratingFirstPartyAutoTodos());

  std::move(saved_fetch_callback)
      .Run(personal_context::FetchContextResult(base::unexpected(
          personal_context::ContextMemoryError::FromExecutionError(
              personal_context::ContextMemoryError::ExecutionError::
                  kUnknown))));
  EXPECT_FALSE(service_.IsGeneratingFirstPartyAutoTodos());
}

TEST_F(ContextHubServiceTest,
       GenerateTabBasedTodos_TabWithNullLastActiveTimeNotEligible) {
  // Tab without last active time is not eligible.
  auto web_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(), sessions::SessionTabHelper::DelegateLookup());
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("https://example.com"));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastActiveTime(base::Time());
  web_contents->WasHidden();

  EXPECT_CALL(mock_page_content_extraction_service_,
              GetExtractedPageContentAndEligibilityForPageAsync(_, _, _))
      .Times(0);

  base::test::TestFuture<bool> future;
  service_.GenerateTabBasedTodos({web_contents->GetWeakPtr()},
                                 future.GetCallback());

  EXPECT_TRUE(future.Get());
  EXPECT_EQ(service_.GetThirdPartyGenerationMetadata().last_generation_time,
            base::Time::Now());
  EXPECT_FALSE(service_.GetThirdPartyGenerationMetadata().has_error);
}

TEST_F(ContextHubServiceTest, GenerateTabBasedTodos_VisibleTabNotEligible) {
  // Tab is visible and therefore not eligible.
  auto web_contents =
      CreateEligibleTab(GURL("https://example.com"), base::Hours(3),
                        /*is_visible=*/true);

  EXPECT_CALL(mock_page_content_extraction_service_,
              GetExtractedPageContentAndEligibilityForPageAsync(_, _, _))
      .Times(0);

  base::test::TestFuture<bool> future;
  service_.GenerateTabBasedTodos({web_contents->GetWeakPtr()},
                                 future.GetCallback());

  EXPECT_TRUE(future.Get());
}

TEST_F(ContextHubServiceTest, GenerateTabBasedTodos_PinnedTabNotEligible) {
  // Tab is pinned and therefore not eligible.
  tabs::MockTabInterface mock_tab;
  ui::UnownedUserDataHost user_data_host;
  ON_CALL(mock_tab, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(user_data_host));
  ON_CALL(mock_tab, IsPinned()).WillByDefault(testing::Return(true));

  auto web_contents = CreateEligibleTab(GURL("https://example.com"));
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));

  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents.get(),
                                                       &mock_tab);

  EXPECT_CALL(mock_page_content_extraction_service_,
              GetExtractedPageContentAndEligibilityForPageAsync(_, _, _))
      .Times(0);

  base::test::TestFuture<bool> future;
  service_.GenerateTabBasedTodos({web_contents->GetWeakPtr()},
                                 future.GetCallback());

  EXPECT_TRUE(future.Get());
  EXPECT_EQ(service_.GetThirdPartyGenerationMetadata().last_generation_time,
            base::Time::Now());
  EXPECT_FALSE(service_.GetThirdPartyGenerationMetadata().has_error);
}

TEST_F(ContextHubServiceTest, GenerateTabBasedTodos_ReentrancyBlocked) {
  auto web_contents = CreateEligibleTab();

  page_content_annotations::PageContentExtractionService::
      GetExtractedPageContentAndEligibilityCallback saved_callback;
  EXPECT_CALL(mock_page_content_extraction_service_,
              GetExtractedPageContentAndEligibilityForPageAsync(
                  testing::Ref(web_contents->GetPrimaryPage()), _, true))
      .WillOnce([&](content::Page&, auto cb, bool) {
        saved_callback = std::move(cb);
      });

  base::test::TestFuture<bool> future1;
  service_.GenerateTabBasedTodos({web_contents->GetWeakPtr()},
                                 future1.GetCallback());

  // Second call while first is in progress should immediately return false.
  base::test::TestFuture<bool> future2;
  service_.GenerateTabBasedTodos({web_contents->GetWeakPtr()},
                                 future2.GetCallback());
  EXPECT_FALSE(future2.Get());

  scoped_refptr<page_content_annotations::RefCountedAnnotatedPageContent> apc =
      base::MakeRefCounted<
          page_content_annotations::RefCountedAnnotatedPageContent>();
  page_content_annotations::ExtractedPageContentResult extracted_result(
      std::move(apc), base::Time::Now(),
      /*is_eligible_for_server_upload=*/true,
      /*screenshot_data=*/{});
  std::move(saved_callback).Run(std::move(extracted_result));
  EXPECT_TRUE(future1.Get());
}

TEST_F(ContextHubServiceTest,
       GenerateTabBasedTodos_NavigatedPageDuringExtraction) {
  auto web_contents = CreateEligibleTab();

  page_content_annotations::PageContentExtractionService::
      GetExtractedPageContentAndEligibilityCallback saved_callback;
  EXPECT_CALL(mock_page_content_extraction_service_,
              GetExtractedPageContentAndEligibilityForPageAsync(
                  testing::Ref(web_contents->GetPrimaryPage()), _, true))
      .WillOnce([&](content::Page&, auto cb, bool) {
        saved_callback = std::move(cb);
      });

  base::test::TestFuture<bool> future;
  service_.GenerateTabBasedTodos({web_contents->GetWeakPtr()},
                                 future.GetCallback());

  // Navigate to a new page, making the old page non-primary.
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("https://example.com/new_page"));

  scoped_refptr<page_content_annotations::RefCountedAnnotatedPageContent> apc =
      base::MakeRefCounted<
          page_content_annotations::RefCountedAnnotatedPageContent>();
  page_content_annotations::ExtractedPageContentResult extracted_result(
      std::move(apc), base::Time::Now(),
      /*is_eligible_for_server_upload=*/true,
      /*screenshot_data=*/{});

  // Old extraction callback returns with extracted page content for old page,
  // but page is no longer primary.
  std::move(saved_callback).Run(std::move(extracted_result));
  EXPECT_TRUE(future.Get());
}

TEST_F(ContextHubServiceTest, GenerateTabBasedTodos_NullWebContents) {
  // Tab is null weak pointer.
  base::test::TestFuture<bool> future;
  service_.GenerateTabBasedTodos({base::WeakPtr<content::WebContents>()},
                                 future.GetCallback());

  EXPECT_TRUE(future.Get());
}

TEST_F(ContextHubServiceTest,
       GenerateTabBasedTodos_SuccessfulGenerationSavesTodo) {
  EXPECT_TRUE(service_.GetThirdPartyGenerationMetadata()
                  .last_generation_time.is_null());

  auto web_contents = CreateEligibleTabWithMockExtraction(
      GURL("https://example.com/item"), "Item Details");

  optimization_guide::proto::ContextHubRequest captured_request;
  ExpectModelExecution(
      CreateTodoResponse("Todo title",
                         optimization_guide::proto::BrowserBasedTodosResponse::
                             GROUP_TYPE_UNFINISHED),
      &captured_request);

  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  EXPECT_CALL(observer, OnThirdPartyAutoTodosGenerationStateChanged(true));
  // Verify that the observer is notified of the todo being saved to the store.
  EXPECT_CALL(observer, OnAutoTodosChanged(ElementsAre(AllOf(
                            Field(&AutoTodoEntry::id, "todo_1"),
                            Field(&AutoTodoEntry::title, "Todo title")))));
  EXPECT_CALL(observer, OnThirdPartyAutoTodosGenerationStateChanged(false));

  base::test::TestFuture<bool> future;
  service_.GenerateTabBasedTodos({web_contents->GetWeakPtr()},
                                 future.GetCallback());
  EXPECT_TRUE(future.Get());
  ASSERT_EQ(captured_request.entry_items_size(), 1);
  EXPECT_GT(captured_request.entry_items(0).tab().last_active_timestamp_ms(),
            0);
  EXPECT_EQ(service_.GetThirdPartyGenerationMetadata().last_generation_time,
            base::Time::Now());
  EXPECT_FALSE(service_.GetThirdPartyGenerationMetadata().has_error);
}

TEST_F(ContextHubServiceTest,
       GenerateTabBasedTodos_PopulatesLastForegroundDuration) {
  tabs::MockTabInterface mock_tab;
  ui::UnownedUserDataHost user_data_host;
  ON_CALL(mock_tab, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(user_data_host));

  auto web_contents = CreateEligibleTabWithMockExtraction(
      GURL("https://example.com/item"), "Item Details");
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));

  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents.get(),
                                                       &mock_tab);
  contextual_tasks::ContextualTasksTabVisitTracker tracker(mock_tab);
  tracker.SetClockForTesting(task_environment_.GetMockTickClock());

  // Simulate a 5-second foreground visit before hiding.
  web_contents->WasShown();
  task_environment_.FastForwardBy(base::Seconds(5));
  web_contents->WasHidden();

  optimization_guide::proto::ContextHubRequest captured_request;
  ExpectModelExecution(
      CreateTodoResponse("Todo title",
                         optimization_guide::proto::BrowserBasedTodosResponse::
                             GROUP_TYPE_UNFINISHED),
      &captured_request);

  base::test::TestFuture<bool> future;
  service_.GenerateTabBasedTodos({web_contents->GetWeakPtr()},
                                 future.GetCallback());
  EXPECT_TRUE(future.Get());
  ASSERT_EQ(captured_request.entry_items_size(), 1);
  EXPECT_EQ(captured_request.entry_items(0).tab().last_foreground_duration_ms(),
            5000);
}

TEST_F(ContextHubServiceTest, GenerateTabBasedTodos_MissingPageContentSkipped) {
  auto web_contents = CreateEligibleTab(GURL("https://example.com/page"));

  // Extraction returns result without page_content (null).
  page_content_annotations::ExtractedPageContentResult extracted_result(
      /*page_content=*/nullptr, base::Time::Now(),
      /*is_eligible_for_server_upload=*/true,
      /*screenshot_data=*/{});

  EXPECT_CALL(mock_page_content_extraction_service_,
              GetExtractedPageContentAndEligibilityForPageAsync(
                  testing::Ref(web_contents->GetPrimaryPage()), _, true))
      .WillOnce(RunOnceCallback<1>(std::move(extracted_result)));

  // Model execution should not be triggered since page content is missing.
  EXPECT_CALL(
      mock_remote_model_executor_,
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kContextHub, _,
                   _, _))
      .Times(0);

  base::test::TestFuture<bool> future;
  service_.GenerateTabBasedTodos({web_contents->GetWeakPtr()},
                                 future.GetCallback());
  EXPECT_TRUE(future.Get());
}

TEST_F(ContextHubServiceTest, GenerateTabBasedTodos_SkipsTabsAlreadyInCache) {
  auto web_contents1 = CreateEligibleTab(GURL("https://example.com/tab1"));
  auto web_contents2 = CreateEligibleTabWithMockExtraction(
      GURL("https://example.com/tab2"), "Tab 2");

  // Pre-populate store with a todo for tab1.
  SessionID session_id1 =
      sessions::SessionTabHelper::IdForTab(web_contents1.get());
  AutoTodoEntry existing_entry;
  existing_entry.title = "Existing Todo";
  ThirdPartyData third_party;
  third_party.tab_id = session_id1.id();
  third_party.group_type = ThirdPartyData::GroupType::kReadingList;
  existing_entry.data = std::move(third_party);

  base::test::TestFuture<bool> add_future;
  service_.UpdateAutoTodo(std::move(existing_entry), add_future.GetCallback());
  EXPECT_TRUE(add_future.Get());

  // Page content extraction service should only be called for tab2, not tab1.
  EXPECT_CALL(mock_page_content_extraction_service_,
              GetExtractedPageContentAndEligibilityForPageAsync(
                  testing::Ref(web_contents1->GetPrimaryPage()), _, _))
      .Times(0);

  ExpectModelExecution(CreateTodoResponse(
      "Todo for tab 2", optimization_guide::proto::BrowserBasedTodosResponse::
                            GROUP_TYPE_UNFINISHED));

  base::test::TestFuture<bool> future;
  service_.GenerateTabBasedTodos(
      {web_contents1->GetWeakPtr(), web_contents2->GetWeakPtr()},
      future.GetCallback());
  EXPECT_TRUE(future.Get());
}

TEST_F(ContextHubServiceTest, GenerateTabBasedTodos_QueuesRequestsOverLimit) {
  // Set the number of tabs to exceed kMaxConcurrentMesRequests (10) to verify
  // request queuing and batch processing.
  constexpr size_t kNumTabs = 12;
  std::vector<std::unique_ptr<content::WebContents>> web_contents_list;
  std::vector<base::WeakPtr<content::WebContents>> tab_ptrs;

  for (size_t i = 0; i < kNumTabs; ++i) {
    auto web_contents = CreateEligibleTabWithMockExtraction(
        GURL("https://example.com/tab" + base::NumberToString(i)),
        "Tab " + base::NumberToString(i));
    tab_ptrs.push_back(web_contents->GetWeakPtr());
    web_contents_list.push_back(std::move(web_contents));
  }

  // Model execution is called for each tab. Tabs exceeding the concurrency
  // limit of 10 are queued and dispatched as in-flight requests complete.
  EXPECT_CALL(
      mock_remote_model_executor_,
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kContextHub, _,
                   _, _))
      .Times(kNumTabs)
      .WillRepeatedly(
          [](optimization_guide::ModelBasedCapabilityKey,
             const google::protobuf::MessageLite& request_metadata,
             const optimization_guide::ModelExecutionOptions&,
             optimization_guide::OptimizationGuideModelExecutionResultCallback
                 callback) {
            int64_t tab_id = 0;
            if (const auto* request = AsContextHubRequest(request_metadata)) {
              EXPECT_EQ(request->entry_items_size(), 1);
              if (request->entry_items_size() == 1) {
                tab_id = request->entry_items(0).tab().tab_id();
              }
            }

            PostModelExecutionResult(
                std::move(callback),
                WrapContextHubResponse(CreateTodoResponse(
                    "Todo for tab " + base::NumberToString(tab_id),
                    optimization_guide::proto::BrowserBasedTodosResponse::
                        GROUP_TYPE_READING_LIST)));
          });

  base::test::TestFuture<bool> future;
  service_.GenerateTabBasedTodos(std::move(tab_ptrs), future.GetCallback());
  EXPECT_TRUE(future.Get());

  // Verify that all generated todos across batches were stored.
  base::test::TestFuture<std::vector<AutoTodoEntry>> todos_future;
  service_.GetAutoTodos(todos_future.GetCallback());
  EXPECT_EQ(kNumTabs, todos_future.Get().size());
}

TEST_F(ContextHubServiceTest, GenerateTabBasedTodos_SkipsInvalidGroupType) {
  auto web_contents1 = CreateEligibleTabWithMockExtraction(
      GURL("https://example.com/tab1"), "Tab 1");

  // GROUP_TYPE_UNSPECIFIED -> kNoMatch, should NOT be saved.
  ExpectModelExecution(CreateTodoResponse(
      "Todo title", optimization_guide::proto::BrowserBasedTodosResponse::
                        GROUP_TYPE_UNSPECIFIED));

  base::test::TestFuture<bool> future;
  service_.GenerateTabBasedTodos({web_contents1->GetWeakPtr()},
                                 future.GetCallback());
  EXPECT_TRUE(future.Get());

  base::test::TestFuture<std::vector<AutoTodoEntry>> todos_future;
  service_.GetAutoTodos(todos_future.GetCallback());
  auto todos = todos_future.Get();
  EXPECT_TRUE(todos.empty());
}

TEST_F(ContextHubServiceTest, GenerateTabBasedTodos_ShoppingCartGroupType) {
  auto web_contents = CreateEligibleTabWithMockExtraction(
      GURL("https://example.com/cart"), "Shopping Cart");

  ExpectModelExecution(CreateTodoResponse(
      "Cart items", optimization_guide::proto::BrowserBasedTodosResponse::
                        GROUP_TYPE_SHOPPING_CART));

  base::test::TestFuture<bool> future;
  service_.GenerateTabBasedTodos({web_contents->GetWeakPtr()},
                                 future.GetCallback());
  EXPECT_TRUE(future.Get());

  base::test::TestFuture<std::vector<AutoTodoEntry>> todos_future;
  service_.GetAutoTodos(todos_future.GetCallback());
  auto todos = todos_future.Get();
  ASSERT_EQ(todos.size(), 1u);
  EXPECT_EQ(todos[0].title, "Cart items");
  ASSERT_TRUE(todos[0].group_type().has_value());
  EXPECT_EQ(todos[0].group_type().value(),
            ThirdPartyData::GroupType::kShoppingCart);
}

TEST_F(ContextHubServiceTest, GenerateTabBasedTodos_EmptyTitleSkipped) {
  auto web_contents = CreateEligibleTabWithMockExtraction(
      GURL("https://example.com/tab"), "Tab");

  ExpectModelExecution(CreateTodoResponse(
      "", optimization_guide::proto::BrowserBasedTodosResponse::
              GROUP_TYPE_NUDGE_TO_CLOSE));

  base::test::TestFuture<bool> future;
  service_.GenerateTabBasedTodos({web_contents->GetWeakPtr()},
                                 future.GetCallback());
  EXPECT_TRUE(future.Get());

  base::test::TestFuture<std::vector<AutoTodoEntry>> todos_future;
  service_.GetAutoTodos(todos_future.GetCallback());
  EXPECT_TRUE(todos_future.Get().empty());
}

TEST_F(ContextHubServiceTest, SaveMemoryBankEntry_Tab) {
  base::test::TestFuture<bool> save_tab_future;
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, GURL("https://example.com"),
                      "Title", "Page text"),
      save_tab_future.GetCallback());
  EXPECT_TRUE(save_tab_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> get_entries_future;
  service_.GetAllEntries(get_entries_future.GetCallback());
  auto entries = get_entries_future.Get();
  ASSERT_EQ(1u, entries.size());
  EXPECT_EQ("Title", entries[0].tab_title);
  EXPECT_EQ(GURL("https://example.com"), entries[0].url);
  EXPECT_EQ(MemoryBankType::kTab, entries[0].type);
}

TEST_F(ContextHubServiceTest, SaveMemoryBankEntry_TextSelection) {
  base::test::TestFuture<bool> save_selection_future;
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTextSelection,
                      GURL("https://example.com"), "Title", "Selection"),
      save_selection_future.GetCallback());
  EXPECT_TRUE(save_selection_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> get_entries_future;
  service_.GetAllEntries(get_entries_future.GetCallback());
  auto entries = get_entries_future.Get();
  ASSERT_EQ(1u, entries.size());
  EXPECT_EQ(MemoryBankType::kTextSelection, entries[0].type);
  EXPECT_EQ("Selection", entries[0].selected_text);
}

TEST_F(ContextHubServiceTest, DeleteEntries) {
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, GURL("https://example1.com"),
                      "Title1", "Page text 1"),
      base::DoNothing());
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, GURL("https://example2.com"),
                      "Title2", "Page text 2"),
      base::DoNothing());

  base::test::TestFuture<std::vector<MemoryBankEntry>> get_entries_future;
  service_.GetAllEntries(get_entries_future.GetCallback());
  auto entries = get_entries_future.Get();
  ASSERT_EQ(2u, entries.size());

  base::test::TestFuture<bool> delete_future;
  std::vector<int64_t> ids_to_delete = {entries[0].id, entries[1].id};
  service_.DeleteEntries(ids_to_delete, delete_future.GetCallback());
  EXPECT_TRUE(delete_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> get_entries_future2;
  service_.GetAllEntries(get_entries_future2.GetCallback());
  EXPECT_TRUE(get_entries_future2.Get().empty());
}

TEST_F(ContextHubServiceTest, GetEntriesByIds) {
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, GURL("https://example1.com"),
                      "Title1", "Page text 1"),
      base::DoNothing());
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, GURL("https://example2.com"),
                      "Title2", "Page text 2"),
      base::DoNothing());

  base::test::TestFuture<std::vector<MemoryBankEntry>> get_entries_future;
  service_.GetAllEntries(get_entries_future.GetCallback());
  auto entries = get_entries_future.Get();
  ASSERT_EQ(2u, entries.size());

  base::test::TestFuture<std::vector<MemoryBankEntry>> by_ids_future;
  service_.GetEntriesByIds({entries[0].id}, by_ids_future.GetCallback());
  auto selected_entries = by_ids_future.Get();
  ASSERT_EQ(1u, selected_entries.size());
  EXPECT_EQ(entries[0].id, selected_entries[0].id);
  EXPECT_EQ(entries[0].tab_title, selected_entries[0].tab_title);
}

TEST_F(ContextHubServiceTest, UpdateMemoryBankEntryAnnotations) {
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, GURL("https://example.com"),
                      "Original Title", "Page text"),
      base::DoNothing());

  base::test::TestFuture<std::vector<MemoryBankEntry>> get_entries_future;
  service_.GetAllEntries(get_entries_future.GetCallback());
  auto entries = get_entries_future.Get();
  ASSERT_EQ(1u, entries.size());
  int64_t id = entries[0].id;

  base::test::TestFuture<bool> update_future;
  service_.UpdateMemoryBankEntryAnnotations(
      id, {"tag1", "tag2"}, "Updated Note", "Updated Collection",
      update_future.GetCallback());
  EXPECT_TRUE(update_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> get_updated_future;
  service_.GetAllEntries(get_updated_future.GetCallback());
  auto updated_entries = get_updated_future.Get();
  ASSERT_EQ(1u, updated_entries.size());
  EXPECT_EQ(id, updated_entries[0].id);
  EXPECT_EQ("Original Title", updated_entries[0].tab_title);
  EXPECT_EQ("Updated Note", updated_entries[0].note);
  EXPECT_EQ("Updated Collection", updated_entries[0].collection);
  EXPECT_THAT(updated_entries[0].tags, ElementsAre("tag1", "tag2"));
}

TEST_F(ContextHubServiceTest, UpdateMemoryBankEntryAnnotations_NotFound) {
  base::test::TestFuture<bool> update_future;
  service_.UpdateMemoryBankEntryAnnotations(
      999999, {"tag1"}, "Note", "Collection", update_future.GetCallback());
  EXPECT_FALSE(update_future.Get());
}

TEST_F(ContextHubServiceTest, GetAllMemoryBankTags) {
  MemoryBankEntry entry1(MemoryBankType::kTab, GURL("https://example1.com"),
                         "Title1", "Page text 1");
  entry1.tags = {"tag1", "tag2"};
  service_.SaveMemoryBankEntry(entry1, base::DoNothing());

  MemoryBankEntry entry2(MemoryBankType::kTab, GURL("https://example2.com"),
                         "Title2", "Page text 2");
  entry2.tags = {"tag2", "tag3"};
  service_.SaveMemoryBankEntry(entry2, base::DoNothing());

  base::test::TestFuture<const std::vector<std::string>&> tags_future;
  service_.GetAllMemoryBankTags(tags_future.GetCallback());
  EXPECT_THAT(tags_future.Get(),
              testing::UnorderedElementsAre("tag1", "tag2", "tag3"));
}

TEST_F(ContextHubServiceTest, GetAllMemoryBankCollections) {
  MemoryBankEntry entry1(MemoryBankType::kTab, GURL("https://example1.com"),
                         "Title1", "Page text 1");
  entry1.collection = "Research";
  service_.SaveMemoryBankEntry(entry1, base::DoNothing());

  MemoryBankEntry entry2(MemoryBankType::kTab, GURL("https://example2.com"),
                         "Title2", "Page text 2");
  entry2.collection = "Recipes";
  service_.SaveMemoryBankEntry(entry2, base::DoNothing());

  base::test::TestFuture<const std::vector<std::string>&> coll_future;
  service_.GetAllMemoryBankCollections(coll_future.GetCallback());
  EXPECT_THAT(coll_future.Get(), testing::ElementsAre("Recipes", "Research"));
}

#if !BUILDFLAG(IS_ANDROID)
optimization_guide::proto::AnnotatedPageContent FakeApc(
    const std::string& title,
    const std::string& text) {
  using optimization_guide::proto::ContentNode;
  optimization_guide::proto::AnnotatedPageContent apc;
  apc.mutable_main_frame_data()->set_title(title);
  ContentNode* root_node = apc.mutable_root_node();
  auto* root_attributes = root_node->mutable_content_attributes();
  root_attributes->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);
  ContentNode* child_node = root_node->add_children_nodes();
  auto* child_attributes = child_node->mutable_content_attributes();
  child_attributes->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  auto* text_data = child_attributes->mutable_text_data();
  text_data->set_text_content(text);
  return apc;
}

TEST_F(ContextHubServiceTest,
       ExtractsPageContentAndSavesToMemoryBankWhenSyncFlagEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kContextHub, features::kMemoryBanks,
                            features::kContextHubTabContextSyncStorage},
      /*disabled_features=*/{features::kContextHubDatabaseStorage});
  const GURL example_url = GURL("https://example.com");
  std::unique_ptr<content::WebContents> web_contents =
      CreateEligibleTab(example_url);
  content::WebContents* raw_web_contents = web_contents.get();
  std::string page_title = "Title";
  std::string apc_text = "APC text with enough words to form a passage";
  content::WebContentsTester::For(raw_web_contents)
      ->SetTitle(base::UTF8ToUTF16(page_title));

  EXPECT_CALL(mock_page_content_extraction_service_,
              GetExtractedPageContentAndEligibilityForPageAsync(
                  testing::Ref(raw_web_contents->GetPrimaryPage()), _, true))
      .WillOnce([&page_title, &apc_text](
                    content::Page& page,
                    page_content_annotations::PageContentExtractionService::
                        GetExtractedPageContentAndEligibilityCallback callback,
                    bool trigger_if_not_cached) {
        page_content_annotations::ExtractedPageContentResult result;
        optimization_guide::proto::AnnotatedPageContent apc =
            FakeApc(page_title, apc_text);
        result.page_content = base::MakeRefCounted<
            page_content_annotations::RefCountedAnnotatedPageContent>(
            std::move(apc));
        std::move(callback).Run(std::move(result));
      });

  base::test::TestFuture<bool> save_future;
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, example_url, page_title),
      save_future.GetCallback(), raw_web_contents->GetWeakPtr());
  EXPECT_TRUE(save_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> get_entries_future;
  service_.GetAllEntries(get_entries_future.GetCallback());
  auto entries = get_entries_future.Get();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].url, example_url);
  ASSERT_TRUE(entries[0].selected_text.has_value());
  EXPECT_EQ(entries[0].selected_text, apc_text);
}

TEST_F(ContextHubServiceTest,
       SavePendingMemoryBankEntry_ExtractsPageContentFromTrackedWebContents) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kContextHub, features::kMemoryBanks},
      /*disabled_features=*/{features::kContextHubTabContextSyncStorage,
                             features::kContextHubDatabaseStorage});
  const GURL example_url = GURL("https://example.com");
  std::unique_ptr<content::WebContents> web_contents =
      CreateEligibleTab(example_url);
  content::WebContents* raw_web_contents = web_contents.get();
  std::string page_title = "Title";
  std::string apc_text = "APC text with enough words to form a passage";
  content::WebContentsTester::For(raw_web_contents)
      ->SetTitle(base::UTF8ToUTF16(page_title));

  EXPECT_CALL(mock_page_content_extraction_service_,
              GetExtractedPageContentAndEligibilityForPageAsync(
                  testing::Ref(raw_web_contents->GetPrimaryPage()), _, true))
      .WillOnce([&page_title, &apc_text](
                    content::Page& page,
                    page_content_annotations::PageContentExtractionService::
                        GetExtractedPageContentAndEligibilityCallback callback,
                    bool trigger_if_not_cached) {
        page_content_annotations::ExtractedPageContentResult result;
        optimization_guide::proto::AnnotatedPageContent apc =
            FakeApc(page_title, apc_text);
        result.page_content = base::MakeRefCounted<
            page_content_annotations::RefCountedAnnotatedPageContent>(
            std::move(apc));
        std::move(callback).Run(std::move(result));
      });

  service_.SetPendingMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, example_url, page_title),
      raw_web_contents->GetWeakPtr());
  EXPECT_TRUE(service_.SavePendingMemoryBankEntry(
      /*tags=*/{"tag1"}, /*note=*/"note1", /*collection=*/"col1"));

  base::test::TestFuture<std::vector<MemoryBankEntry>> get_entries_future;
  service_.GetAllEntries(get_entries_future.GetCallback());
  auto entries = get_entries_future.Get();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].url, example_url);
  EXPECT_EQ(entries[0].note, "note1");
  EXPECT_EQ(entries[0].collection, "col1");
  EXPECT_THAT(entries[0].tags, testing::ElementsAre("tag1"));
  ASSERT_TRUE(entries[0].selected_text.has_value());
  EXPECT_EQ(entries[0].selected_text, apc_text);
}

TEST_F(ContextHubServiceTest,
       ExtractsPageContentWithMultipleNodesAndJoinsWithSpace) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kContextHub, features::kMemoryBanks},
      /*disabled_features=*/{features::kContextHubTabContextSyncStorage,
                             features::kContextHubDatabaseStorage});
  const GURL example_url = GURL("https://example.com");
  std::unique_ptr<content::WebContents> web_contents =
      CreateEligibleTab(example_url);
  content::WebContents* raw_web_contents = web_contents.get();
  std::string page_title = "Title";

  EXPECT_CALL(mock_page_content_extraction_service_,
              GetExtractedPageContentAndEligibilityForPageAsync(
                  testing::Ref(raw_web_contents->GetPrimaryPage()), _, true))
      .WillOnce([](content::Page& page,
                   page_content_annotations::PageContentExtractionService::
                       GetExtractedPageContentAndEligibilityCallback callback,
                   bool trigger_if_not_cached) {
        using optimization_guide::proto::ContentNode;
        optimization_guide::proto::AnnotatedPageContent apc;
        ContentNode* root_node = apc.mutable_root_node();
        root_node->mutable_content_attributes()->set_attribute_type(
            optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT);

        ContentNode* child1 = root_node->add_children_nodes();
        child1->mutable_content_attributes()->set_attribute_type(
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
        child1->mutable_content_attributes()
            ->mutable_text_data()
            ->set_text_content("First node");

        ContentNode* child2 = root_node->add_children_nodes();
        child2->mutable_content_attributes()->set_attribute_type(
            optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
        child2->mutable_content_attributes()
            ->mutable_text_data()
            ->set_text_content("Second node");

        page_content_annotations::ExtractedPageContentResult result;
        result.page_content = base::MakeRefCounted<
            page_content_annotations::RefCountedAnnotatedPageContent>(
            std::move(apc));
        std::move(callback).Run(std::move(result));
      });

  base::test::TestFuture<bool> save_future;
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, example_url, page_title),
      save_future.GetCallback(), raw_web_contents->GetWeakPtr());
  EXPECT_TRUE(save_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> get_entries_future;
  service_.GetAllEntries(get_entries_future.GetCallback());
  auto entries = get_entries_future.Get();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].url, example_url);
  ASSERT_TRUE(entries[0].selected_text.has_value());
  EXPECT_EQ(entries[0].selected_text, "First node Second node");
}

TEST_F(ContextHubServiceTest,
       SaveMemoryBankEntry_EmptyPageContentSavesWithNullSelectedText) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kContextHub, features::kMemoryBanks},
      /*disabled_features=*/{features::kContextHubTabContextSyncStorage,
                             features::kContextHubDatabaseStorage});
  const GURL example_url = GURL("https://example.com");
  std::unique_ptr<content::WebContents> web_contents =
      CreateEligibleTab(example_url);
  content::WebContents* raw_web_contents = web_contents.get();
  std::string page_title = "Title";

  EXPECT_CALL(mock_page_content_extraction_service_,
              GetExtractedPageContentAndEligibilityForPageAsync(
                  testing::Ref(raw_web_contents->GetPrimaryPage()), _, true))
      .WillOnce([](content::Page& page,
                   page_content_annotations::PageContentExtractionService::
                       GetExtractedPageContentAndEligibilityCallback callback,
                   bool trigger_if_not_cached) {
        page_content_annotations::ExtractedPageContentResult result;
        result.page_content = base::MakeRefCounted<
            page_content_annotations::RefCountedAnnotatedPageContent>();
        std::move(callback).Run(std::move(result));
      });

  base::test::TestFuture<bool> save_future;
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, example_url, page_title),
      save_future.GetCallback(), raw_web_contents->GetWeakPtr());
  EXPECT_TRUE(save_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> get_entries_future;
  service_.GetAllEntries(get_entries_future.GetCallback());
  auto entries = get_entries_future.Get();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].url, example_url);
  EXPECT_FALSE(entries[0].selected_text.has_value());
}

// Exercises memory bank embeddings with the database backend and a test
// embedder that embeds every passage asynchronously.
class ContextHubServiceEmbeddingsTest : public ContextHubServiceTest {
 protected:
  static constexpr char kTestImageUrl[] = "https://example.com/photo.png";

  ContextHubServiceEmbeddingsTest() {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitAndEnableFeature(
        features::kMemoryBankImageCaptions);
  }
  class TestContextHubBackend : public ContextHubBackendImpl {
   public:
    using StoreEmbeddingsCallback =
        base::RepeatingCallback<void(int64_t, size_t)>;

    TestContextHubBackend(const base::FilePath& db_path,
                          StoreEmbeddingsCallback on_store_embeddings,
                          base::OnceClosure on_initial_backfill_complete,
                          bool fail_set_embeddings_version)
        : ContextHubBackendImpl(db_path),
          on_store_embeddings_(std::move(on_store_embeddings)),
          on_initial_backfill_complete_(
              std::move(on_initial_backfill_complete)),
          fail_set_embeddings_version_(fail_set_embeddings_version) {}

    void AddOrUpdateMemoryBankEmbeddings(
        int64_t entry_id,
        std::vector<passage_embeddings::Embedding> embeddings,
        OperationCompleteCallback callback) override {
      on_store_embeddings_.Run(entry_id, embeddings.size());
      ContextHubBackendImpl::AddOrUpdateMemoryBankEmbeddings(
          entry_id, std::move(embeddings), std::move(callback));
    }

    void SetMemoryBankEmbeddingsVersion(
        int64_t version,
        OperationCompleteCallback callback) override {
      if (fail_set_embeddings_version_) {
        std::move(callback).Run(false);
        return;
      }
      ContextHubBackendImpl::SetMemoryBankEmbeddingsVersion(
          version, std::move(callback));
    }

    void GetMemoryBankEntryIdsWithoutEmbeddings(
        GetIdsCallback callback) override {
      if (on_initial_backfill_complete_) {
        callback =
            std::move(callback).Then(std::move(on_initial_backfill_complete_));
      }
      ContextHubBackendImpl::GetMemoryBankEntryIdsWithoutEmbeddings(
          std::move(callback));
    }

   private:
    StoreEmbeddingsCallback on_store_embeddings_;
    base::OnceClosure on_initial_backfill_complete_;
    const bool fail_set_embeddings_version_;
  };

  // Embeds passages asynchronously like `TestEmbedder`, unless a test uses
  // `HoldJob()` to finish the job later with `CompleteHeldJob()`.
  class MockEmbedder : public passage_embeddings::TestEmbedder {
   public:
    MockEmbedder() {
      ON_CALL(*this, ComputePassagesEmbeddings)
          .WillByDefault([this](auto priority, auto passages, auto callback) {
            return TestEmbedder::ComputePassagesEmbeddings(
                priority, std::move(passages), std::move(callback));
          });
    }

    MOCK_METHOD(Job,
                ComputePassagesEmbeddings,
                (passage_embeddings::PassagePriority priority,
                 std::vector<std::string> passages,
                 ComputePassagesEmbeddingsCallback callback),
                (override));

    // Returns an action that holds the job until `CompleteHeldJob()`.
    auto HoldJob() {
      return [this](auto priority, auto passages, auto callback) {
        held_callback_ = std::move(callback);
        return Job(GetWeakPtr(), kHeldJobId);
      };
    }

    void CompleteHeldJob(passage_embeddings::ComputeEmbeddingsStatus status) {
      std::move(held_callback_).Run({}, {}, kHeldJobId, status);
    }

   private:
    static constexpr uint64_t kHeldJobId = 1000;
    ComputePassagesEmbeddingsCallback held_callback_;
  };

  // Creates `database_service_`, which stores memory bank entries in a database
  // under `profile_`. Embeddings are only computed once embedder metadata is
  // provided (`with_embedder_metadata` or `EmbedderMetadataUpdated`).
  void CreateDatabaseService(bool with_embedder_metadata = true,
                             std::unique_ptr<TestImageCaptionModelBroker>
                                 caption_model_broker = nullptr) {
    mock_image_fetcher_ = nullptr;
    database_service_.reset();
    caption_model_broker_ = std::move(caption_model_broker);
    base::test::TestFuture<void> initial_backfill_future;
    auto backend = std::make_unique<TestContextHubBackend>(
        profile_.GetPath().Append(FILE_PATH_LITERAL("ContextHub.db")),
        store_embeddings_future_.GetRepeatingCallback(),
        initial_backfill_future.GetCallback(), fail_set_embeddings_version_);
    auto memory_bank = std::make_unique<DatabaseMemoryBank>(*backend);
    database_service_ = std::make_unique<ContextHubService>(
        &profile_, identity_test_environment_.identity_manager(),
        &mock_personal_context_service_, &mock_remote_model_executor_,
        &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
        &mock_embedder_,
        with_embedder_metadata ? &embedder_metadata_provider_ : nullptr,
        std::move(memory_bank), std::make_unique<InMemoryTabGroupStore>(),
        std::move(backend), /*auto_todos_store=*/nullptr,
        caption_model_broker_ ? caption_model_broker_->CreateClient()
                              : nullptr);
    auto mock_image_fetcher =
        std::make_unique<testing::NiceMock<image_fetcher::MockImageFetcher>>();
    mock_image_fetcher_ = mock_image_fetcher.get();
    database_service_->SetImageFetcherForTesting(std::move(mock_image_fetcher));
    if (with_embedder_metadata && !fail_set_embeddings_version_) {
      // Wait for the backfill started by the initial metadata to finish, so
      // entries saved by the test are embedded only by their own save-time job.
      EXPECT_TRUE(initial_backfill_future.Wait());
    }
  }

  TestImageCaptionModelBroker& CreateDatabaseServiceWithCaptionModel(
      std::string response_text) {
    CreateDatabaseService(
        /*with_embedder_metadata=*/true,
        std::make_unique<TestImageCaptionModelBroker>(
            std::move(response_text)));
    return *caption_model_broker_;
  }

  static MemoryBankEntry MakeImageEntry(
      std::string tab_title = "",
      const GURL& image_url = GURL(kTestImageUrl)) {
    return MemoryBankEntry(MemoryBankType::kImage, GURL("https://example.com"),
                           std::move(tab_title), /*selected_text=*/std::nullopt,
                           image_url);
  }

  // Saves `entry` and returns its ID.
  int64_t SaveEntry(
      MemoryBankEntry entry,
      base::WeakPtr<content::WebContents> web_contents = nullptr) {
    base::test::TestFuture<bool> save_future;
    database_service_->SaveMemoryBankEntry(
        std::move(entry), save_future.GetCallback(), std::move(web_contents));
    EXPECT_TRUE(save_future.Get());
    return ++last_entry_id_;
  }

  passage_embeddings::TestEmbedderMetadataProvider embedder_metadata_provider_;
  testing::NiceMock<MockEmbedder> mock_embedder_;
  bool fail_set_embeddings_version_ = false;
  int64_t last_entry_id_ = 0;
  // Receives the entry ID and embedding count of each store request.
  base::test::TestFuture<int64_t, size_t> store_embeddings_future_;
  std::unique_ptr<TestImageCaptionModelBroker> caption_model_broker_;
  // Destroyed before `mock_embedder_`, which must outlive its jobs.
  std::unique_ptr<ContextHubService> database_service_;
  // Declared after `database_service_`, which owns the `MockImageFetcher`.
  raw_ptr<image_fetcher::MockImageFetcher> mock_image_fetcher_ = nullptr;
};

TEST_F(ContextHubServiceEmbeddingsTest,
       SaveTextSelection_StoresEmbeddingPerPassage) {
  CreateDatabaseService();

  // Short selection with title: 1 text passage + title + title with URL.
  const int64_t short_id = SaveEntry(MemoryBankEntry(
      MemoryBankType::kTextSelection, GURL("https://example.com/1"), "Title",
      "The highlighted text"));
  EXPECT_EQ(std::make_tuple(short_id, size_t{3}),
            store_embeddings_future_.Take());

  // 250-word selection with title: 3 text passages (up to 100 words each,
  // keeping the short trailing chunk) + title + title with URL.
  const int64_t long_id = SaveEntry(MemoryBankEntry(
      MemoryBankType::kTextSelection, GURL("https://example.com/2"), "Title",
      base::JoinString(std::vector<std::string>(250, "word"), " ")));
  EXPECT_EQ(std::make_tuple(long_id, size_t{5}),
            store_embeddings_future_.Take());

  // Selection without title: only the text passage.
  const int64_t untitled_id = SaveEntry(
      MemoryBankEntry(MemoryBankType::kTextSelection,
                      GURL("https://example.com/3"), "", "Untitled text"));
  EXPECT_EQ(std::make_tuple(untitled_id, size_t{1}),
            store_embeddings_future_.Take());
}

TEST_F(ContextHubServiceEmbeddingsTest, SaveTab_StoresEmbeddingPerPassage) {
  CreateDatabaseService();
  const GURL example_url("https://example.com");
  std::unique_ptr<content::WebContents> web_contents =
      CreateEligibleTab(example_url);
  // 250 words of page content split into 3 passages of at most 100 words each.
  page_content_annotations::ExtractedPageContentResult extracted_result(
      base::MakeRefCounted<
          page_content_annotations::RefCountedAnnotatedPageContent>(FakeApc(
          "Title",
          base::JoinString(std::vector<std::string>(250, "word"), " "))),
      base::Time::Now(), /*is_eligible_for_server_upload=*/true,
      /*screenshot_data=*/{});
  EXPECT_CALL(mock_page_content_extraction_service_,
              GetExtractedPageContentAndEligibilityForPageAsync(
                  testing::Ref(web_contents->GetPrimaryPage()), _, true))
      .WillOnce(RunOnceCallback<1>(std::move(extracted_result)));

  const int64_t id =
      SaveEntry(MemoryBankEntry(MemoryBankType::kTab, example_url, "Title"),
                web_contents->GetWeakPtr());

  // Three page content passages, plus the title and the title with the URL.
  EXPECT_EQ(std::make_tuple(id, size_t{5}), store_embeddings_future_.Take());
}

TEST_F(ContextHubServiceEmbeddingsTest,
       EmbedderMetadataUpdated_BackfillsAndRecomputesOnNewVersion) {
  // Save an entry before the embeddings model metadata is available.
  CreateDatabaseService(/*with_embedder_metadata=*/false);
  const int64_t id = SaveEntry(MemoryBankEntry(
      MemoryBankType::kTextSelection, GURL("https://example.com"), "Title",
      "The highlighted text"));
  EXPECT_FALSE(store_embeddings_future_.IsReady());

  // Receiving valid metadata backfills the missing embeddings.
  database_service_->EmbedderMetadataUpdated(
      passage_embeddings::EmbedderMetadata(
          passage_embeddings::kEmbeddingsModelVersion, 3, 512));
  ASSERT_EQ(std::make_tuple(id, size_t{3}), store_embeddings_future_.Take());

  // Updating to a new model version wipes previous embeddings and recomputes
  // them.
  database_service_->EmbedderMetadataUpdated(
      passage_embeddings::EmbedderMetadata(
          passage_embeddings::kEmbeddingsModelVersion + 1, 3, 512));
  EXPECT_EQ(std::make_tuple(id, size_t{3}), store_embeddings_future_.Take());
}

TEST_F(ContextHubServiceEmbeddingsTest,
       EmbedderMetadataUpdated_VersionNotRecorded_DoesNotComputeEmbeddings) {
  fail_set_embeddings_version_ = true;
  CreateDatabaseService();
  EXPECT_CALL(mock_embedder_, ComputePassagesEmbeddings).Times(0);

  SaveEntry(MemoryBankEntry(MemoryBankType::kTextSelection,
                            GURL("https://example.com"), "Title",
                            "The highlighted text"));
}

TEST_F(ContextHubServiceEmbeddingsTest,
       EmbeddingFailure_DoesNotStoreEmbeddings) {
  CreateDatabaseService();
  EXPECT_CALL(mock_embedder_, ComputePassagesEmbeddings)
      .WillOnce(mock_embedder_.HoldJob());

  SaveEntry(MemoryBankEntry(MemoryBankType::kTextSelection,
                            GURL("https://example.com"), "Title",
                            "The highlighted text"));
  mock_embedder_.CompleteHeldJob(
      passage_embeddings::ComputeEmbeddingsStatus::kExecutionFailure);

  EXPECT_FALSE(store_embeddings_future_.IsReady());
}

TEST_F(ContextHubServiceEmbeddingsTest,
       DeleteEntries_DropsInFlightEmbeddingJob) {
  CreateDatabaseService();
  EXPECT_CALL(mock_embedder_, ComputePassagesEmbeddings)
      .WillOnce(mock_embedder_.HoldJob());
  const int64_t id = SaveEntry(MemoryBankEntry(
      MemoryBankType::kTextSelection, GURL("https://example.com"), "Title",
      "The highlighted text"));

  base::test::TestFuture<bool> delete_future;
  const std::vector<int64_t> ids_to_delete = {id};
  database_service_->DeleteEntries(ids_to_delete, delete_future.GetCallback());
  ASSERT_TRUE(delete_future.Get());

  mock_embedder_.CompleteHeldJob(
      passage_embeddings::ComputeEmbeddingsStatus::kSuccess);

  EXPECT_FALSE(store_embeddings_future_.IsReady());
}

TEST_F(ContextHubServiceEmbeddingsTest,
       SaveImage_StoresMetadataPassageEmbedding) {
  CreateDatabaseService();
  EXPECT_CALL(mock_embedder_,
              ComputePassagesEmbeddings(
                  _, ElementsAre("Page Title My note Recipes food ramen"), _));

  MemoryBankEntry entry = MakeImageEntry("  Page Title  ");
  entry.note = "  My note\n";
  entry.collection = " Recipes ";
  entry.tags = {" food ", "   ", "ramen"};
  const int64_t id = SaveEntry(std::move(entry));

  EXPECT_EQ(std::make_tuple(id, size_t{1}), store_embeddings_future_.Take());
}

TEST_F(ContextHubServiceEmbeddingsTest,
       SaveImage_EmptyTitleAndAnnotations_DoesNotStoreEmbedding) {
  CreateDatabaseService();
  EXPECT_CALL(mock_embedder_, ComputePassagesEmbeddings).Times(0);

  MemoryBankEntry entry = MakeImageEntry("   ");
  entry.note = " \t ";
  entry.tags = {"  "};
  SaveEntry(std::move(entry));

  EXPECT_FALSE(store_embeddings_future_.IsReady());
}

TEST_F(ContextHubServiceEmbeddingsTest,
       UpdateImageAnnotations_RecomputesEmbedding) {
  CreateDatabaseService();
  EXPECT_CALL(mock_embedder_,
              ComputePassagesEmbeddings(_, ElementsAre("Page Title"), _));
  const int64_t id = SaveEntry(MakeImageEntry("Page Title"));
  EXPECT_EQ(std::make_tuple(id, size_t{1}), store_embeddings_future_.Take());

  EXPECT_CALL(
      mock_embedder_,
      ComputePassagesEmbeddings(
          _,
          ElementsAre("Page Title System overview Design diagram architecture"),
          _));
  base::test::TestFuture<bool> update_future;
  database_service_->UpdateMemoryBankEntryAnnotations(
      id, /*tags=*/{"diagram", "architecture"}, /*note=*/"System overview",
      /*collection=*/"Design", update_future.GetCallback());
  ASSERT_TRUE(update_future.Get());

  EXPECT_EQ(std::make_tuple(id, size_t{1}), store_embeddings_future_.Take());
}

TEST_F(ContextHubServiceEmbeddingsTest,
       UpdateImageAnnotations_ClearedToEmpty_DropsInFlightEmbeddingJob) {
  CreateDatabaseService();
  EXPECT_CALL(mock_embedder_,
              ComputePassagesEmbeddings(_, ElementsAre("Initial note"), _))
      .WillOnce(mock_embedder_.HoldJob());
  MemoryBankEntry entry = MakeImageEntry();
  entry.note = "Initial note";
  const int64_t id = SaveEntry(std::move(entry));

  // Start an annotation update with non-empty text, then immediately clear all
  // annotations so the resulting empty passage drops the in-flight embedding
  // job without starting an intermediate embedding job.
  EXPECT_CALL(mock_embedder_, ComputePassagesEmbeddings).Times(0);
  base::test::TestFuture<bool> first_update_future;
  database_service_->UpdateMemoryBankEntryAnnotations(
      id, /*tags=*/{"tag"}, /*note=*/"Updated note",
      /*collection=*/std::nullopt, first_update_future.GetCallback());
  base::test::TestFuture<bool> clear_update_future;
  database_service_->UpdateMemoryBankEntryAnnotations(
      id, /*tags=*/{}, /*note=*/std::nullopt, /*collection=*/std::nullopt,
      clear_update_future.GetCallback());
  ASSERT_TRUE(first_update_future.Get());
  ASSERT_TRUE(clear_update_future.Get());

  // Ensure the second `GetMemoryBankEntriesByIds()` callback has run by
  // executing another backend round-trip.
  base::test::TestFuture<std::vector<MemoryBankEntry>> entries_future;
  database_service_->GetEntriesByIds({id}, entries_future.GetCallback());
  ASSERT_EQ(entries_future.Take().size(), 1u);

  mock_embedder_.CompleteHeldJob(
      passage_embeddings::ComputeEmbeddingsStatus::kSuccess);
  EXPECT_FALSE(store_embeddings_future_.IsReady());
}

TEST_F(ContextHubServiceEmbeddingsTest,
       SearchMemoryBankEntries_ReturnsMatchingEntry) {
  CreateDatabaseService();
  const int64_t id = SaveEntry(MemoryBankEntry(
      MemoryBankType::kTextSelection, GURL("https://example.com"), "Title",
      "The highlighted text"));
  ASSERT_EQ(std::make_tuple(id, size_t{3}), store_embeddings_future_.Take());

  // The test embedder maps every passage to the same embedding, so the query
  // scores 1.0 against the stored entry.
  base::test::TestFuture<std::vector<MemoryBankEntry>> search_future;
  database_service_->SearchMemoryBankEntries("highlighted",
                                             search_future.GetCallback());
  EXPECT_THAT(search_future.Get(),
              ElementsAre(Field(&MemoryBankEntry::id, id)));
}

TEST_F(ContextHubServiceEmbeddingsTest,
       SearchMemoryBankEntries_ScoreThresholdFiltersResults) {
  // Similarity scores never exceed 1.0, so this threshold filters everything.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kMemoryBanks, {{"MemoryBankSearchScoreThreshold", "1.1"}});
  CreateDatabaseService();
  const int64_t id = SaveEntry(MemoryBankEntry(
      MemoryBankType::kTextSelection, GURL("https://example.com"), "Title",
      "The highlighted text"));
  ASSERT_EQ(std::make_tuple(id, size_t{3}), store_embeddings_future_.Take());

  base::test::TestFuture<std::vector<MemoryBankEntry>> search_future;
  database_service_->SearchMemoryBankEntries("highlighted",
                                             search_future.GetCallback());
  EXPECT_THAT(search_future.Get(), IsEmpty());
}

TEST_F(ContextHubServiceEmbeddingsTest,
       SearchMemoryBankEntries_ReturnsNothingWithoutEmbedderMetadata) {
  CreateDatabaseService(/*with_embedder_metadata=*/false);
  SaveEntry(MemoryBankEntry(MemoryBankType::kTextSelection,
                            GURL("https://example.com"), "Title",
                            "The highlighted text"));

  base::test::TestFuture<std::vector<MemoryBankEntry>> search_future;
  database_service_->SearchMemoryBankEntries("highlighted",
                                             search_future.GetCallback());
  EXPECT_THAT(search_future.Get(), IsEmpty());
}

TEST_F(ContextHubServiceEmbeddingsTest,
       SearchMemoryBankEntries_BlankQueryReturnsNothing) {
  CreateDatabaseService();
  const int64_t id = SaveEntry(MemoryBankEntry(
      MemoryBankType::kTextSelection, GURL("https://example.com"), "Title",
      "The highlighted text"));
  ASSERT_EQ(std::make_tuple(id, size_t{3}), store_embeddings_future_.Take());

  base::test::TestFuture<std::vector<MemoryBankEntry>> search_future;
  database_service_->SearchMemoryBankEntries("  ", search_future.GetCallback());
  EXPECT_THAT(search_future.Get(), IsEmpty());
}

TEST_F(ContextHubServiceEmbeddingsTest,
       SearchMemoryBankEntries_NewerQuerySupersedesPrevious) {
  CreateDatabaseService();
  const int64_t id = SaveEntry(MemoryBankEntry(
      MemoryBankType::kTextSelection, GURL("https://example.com"), "Title",
      "The highlighted text"));
  ASSERT_EQ(std::make_tuple(id, size_t{3}), store_embeddings_future_.Take());

  // Start a second search before the first query's embedding is computed.
  base::test::TestFuture<std::vector<MemoryBankEntry>> first_search_future;
  base::test::TestFuture<std::vector<MemoryBankEntry>> second_search_future;
  database_service_->SearchMemoryBankEntries("high",
                                             first_search_future.GetCallback());
  database_service_->SearchMemoryBankEntries(
      "highlighted", second_search_future.GetCallback());

  EXPECT_THAT(first_search_future.Get(), IsEmpty());
  EXPECT_THAT(second_search_future.Get(),
              ElementsAre(Field(&MemoryBankEntry::id, id)));
}

TEST_F(ContextHubServiceEmbeddingsTest,
       SaveImage_WithOnDeviceCaption_StoresCombinedPassageEmbedding) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  CreateDatabaseServiceWithCaptionModel(
      "  A steaming bowl of tonkotsu ramen with sliced pork and green "
      "onions.\n");

  EXPECT_CALL(*mock_image_fetcher_,
              FetchImageAndData_(GURL(kTestImageUrl), _, _, _))
      .WillOnce(FulfillImageFetch(gfx::test::CreateImage(16, 16)));
  EXPECT_CALL(
      mock_embedder_,
      ComputePassagesEmbeddings(
          _,
          ElementsAre("A steaming bowl of tonkotsu ramen with sliced pork "
                      "and green onions. Page Title My note Recipes food"),
          _));

  MemoryBankEntry entry = MakeImageEntry("Page Title");
  entry.note = "My note";
  entry.collection = "Recipes";
  entry.tags = {"food"};
  const int64_t id = SaveEntry(std::move(entry));

  EXPECT_EQ(std::make_tuple(id, size_t{1}), store_embeddings_future_.Take());
}

TEST_F(
    ContextHubServiceEmbeddingsTest,
    SaveImage_EmptyMetadataWithOnDeviceCaption_StoresCaptionPassageEmbedding) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  CreateDatabaseServiceWithCaptionModel(
      "Whiteboard diagram showing service architecture.");

  const GURL image_url("https://example.com/diagram.png");
  EXPECT_CALL(*mock_image_fetcher_, FetchImageAndData_(image_url, _, _, _))
      .WillOnce(FulfillImageFetch(gfx::test::CreateImage(16, 16)));
  EXPECT_CALL(
      mock_embedder_,
      ComputePassagesEmbeddings(
          _, ElementsAre("Whiteboard diagram showing service architecture."),
          _));

  const int64_t id = SaveEntry(MakeImageEntry(/*tab_title=*/"", image_url));

  EXPECT_EQ(std::make_tuple(id, size_t{1}), store_embeddings_future_.Take());
}

TEST_F(ContextHubServiceEmbeddingsTest,
       SaveImage_ImageCaptionsFeatureDisabled_FallsBackToMetadataPassage) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndDisableFeature(
      features::kMemoryBankImageCaptions);
  CreateDatabaseServiceWithCaptionModel("Unused caption");

  EXPECT_CALL(*mock_image_fetcher_, FetchImageAndData_).Times(0);
  EXPECT_CALL(mock_embedder_,
              ComputePassagesEmbeddings(_, ElementsAre("Page Title"), _));

  const int64_t id = SaveEntry(MakeImageEntry("Page Title"));

  EXPECT_EQ(std::make_tuple(id, size_t{1}), store_embeddings_future_.Take());
}

TEST_F(ContextHubServiceEmbeddingsTest,
       SaveImage_OnDeviceModelUnavailable_FallsBackToMetadataPassage) {
  TestImageCaptionModelBroker& model_broker =
      CreateDatabaseServiceWithCaptionModel("Unused caption");
  model_broker.SetAvailable(false);

  EXPECT_CALL(*mock_image_fetcher_, FetchImageAndData_).Times(0);
  EXPECT_CALL(mock_embedder_,
              ComputePassagesEmbeddings(_, ElementsAre("Page Title"), _));

  const int64_t id = SaveEntry(MakeImageEntry("Page Title"));

  EXPECT_EQ(std::make_tuple(id, size_t{1}), store_embeddings_future_.Take());
}

TEST_F(
    ContextHubServiceEmbeddingsTest,
    SaveImage_ModelBecomesPendingAssetsDuringFetch_FallsBackWithoutBlockingQueue) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  TestImageCaptionModelBroker& model_broker =
      CreateDatabaseServiceWithCaptionModel("Visual caption");

  const GURL first_image_url("https://example.com/first.png");
  const GURL second_image_url("https://example.com/second.png");
  HeldImageFetch first_fetch;
  EXPECT_CALL(*mock_image_fetcher_,
              FetchImageAndData_(first_image_url, _, _, _))
      .WillOnce(first_fetch.Hold());
  EXPECT_CALL(*mock_image_fetcher_,
              FetchImageAndData_(second_image_url, _, _, _))
      .Times(0);
  EXPECT_CALL(mock_embedder_,
              ComputePassagesEmbeddings(_, ElementsAre("First Page"), _));
  EXPECT_CALL(mock_embedder_,
              ComputePassagesEmbeddings(_, ElementsAre("Second Page"), _));

  const int64_t first_id =
      SaveEntry(MakeImageEntry("First Page", first_image_url));
  const int64_t second_id =
      SaveEntry(MakeImageEntry("Second Page", second_image_url));
  ASSERT_TRUE(first_fetch.WaitUntilStarted());

  // If the model transitions to `kPendingAssets` while the image fetch is in
  // flight, the job must fall back to metadata immediately instead of hanging
  // the serial caption queue.
  model_broker.SetUnavailable(
      optimization_guide::mojom::ModelUnavailableReason::kPendingAssets);
  first_fetch.Complete(gfx::test::CreateImage(16, 16));

  EXPECT_EQ(std::make_tuple(first_id, size_t{1}),
            store_embeddings_future_.Take());
  EXPECT_EQ(std::make_tuple(second_id, size_t{1}),
            store_embeddings_future_.Take());
}

TEST_F(ContextHubServiceEmbeddingsTest,
       UpdateImageAnnotations_DuringImageCaptionJob_DropsStaleCaptionResult) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  CreateDatabaseServiceWithCaptionModel("Visual caption");

  testing::NiceMock<MockServiceObserver> observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(database_service_.get());

  HeldImageFetch initial_fetch;
  {
    testing::InSequence seq;
    EXPECT_CALL(*mock_image_fetcher_,
                FetchImageAndData_(GURL(kTestImageUrl), _, _, _))
        .WillOnce(initial_fetch.Hold());
    EXPECT_CALL(*mock_image_fetcher_,
                FetchImageAndData_(GURL(kTestImageUrl), _, _, _))
        .WillOnce(FulfillImageFetch(gfx::test::CreateImage(16, 16)));
  }

  const int64_t id = SaveEntry(MakeImageEntry("Page Title"));
  ASSERT_TRUE(initial_fetch.WaitUntilStarted());

  // Complete the save-time caption job right as `OnMemoryBankEntryUpdated()`
  // records the pending annotation lookup, so `OnImageCaptionGenerated()` drops
  // the stale pre-update entry and only embeds the updated entry once fetched.
  EXPECT_CALL(observer, OnMemoryBankEntryUpdated(id, _, _, _))
      .WillOnce([&initial_fetch] { initial_fetch.Complete(gfx::Image()); });
  EXPECT_CALL(
      mock_embedder_,
      ComputePassagesEmbeddings(
          _,
          ElementsAre("Visual caption Page Title Updated note Design diagram"),
          _));

  base::test::TestFuture<bool> update_future;
  database_service_->UpdateMemoryBankEntryAnnotations(
      id, /*tags=*/{"diagram"}, /*note=*/"Updated note",
      /*collection=*/"Design", update_future.GetCallback());
  ASSERT_TRUE(update_future.Get());

  EXPECT_EQ(std::make_tuple(id, size_t{1}), store_embeddings_future_.Take());
}

TEST_F(ContextHubServiceEmbeddingsTest,
       DeleteEntries_DropsInFlightImageCaptionJob) {
  if (!optimization_guide::features::IsOnDeviceExecutionEnabled()) {
    GTEST_SKIP() << "On-device execution is not enabled on this platform.";
  }
  CreateDatabaseServiceWithCaptionModel("Visual caption");

  const GURL first_image_url("https://example.com/first.png");
  const GURL second_image_url("https://example.com/second.png");
  HeldImageFetch first_fetch;
  EXPECT_CALL(*mock_image_fetcher_,
              FetchImageAndData_(first_image_url, _, _, _))
      .WillOnce(first_fetch.Hold());
  EXPECT_CALL(*mock_image_fetcher_,
              FetchImageAndData_(second_image_url, _, _, _))
      .WillOnce(FulfillImageFetch(gfx::test::CreateImage(16, 16)));
  EXPECT_CALL(mock_embedder_,
              ComputePassagesEmbeddings(
                  _, ElementsAre("Visual caption Second Page"), _));

  const int64_t first_id =
      SaveEntry(MakeImageEntry("First Page", first_image_url));
  const int64_t second_id =
      SaveEntry(MakeImageEntry("Second Page", second_image_url));
  ASSERT_TRUE(first_fetch.WaitUntilStarted());

  // Delete the first image entry while its image fetch is still in flight. This
  // drops the first job and starts the queued job for `second_id`.
  base::test::TestFuture<bool> delete_future;
  const std::vector<int64_t> ids_to_delete = {first_id};
  database_service_->DeleteEntries(ids_to_delete, delete_future.GetCallback());
  ASSERT_TRUE(delete_future.Get());

  // Completing the first image fetch after deletion must not compute or store
  // embeddings for the deleted entry.
  first_fetch.Complete(gfx::test::CreateImage(16, 16));

  EXPECT_EQ(std::make_tuple(second_id, size_t{1}),
            store_embeddings_future_.Take());
}
#endif

TEST_F(ContextHubServiceTest,
       SearchMemoryBankEntries_ReturnsNothingWithoutBackend) {
  // `service_` has neither a database backend nor an embedder.
  base::test::TestFuture<std::vector<MemoryBankEntry>> search_future;
  service_.SearchMemoryBankEntries("highlighted", search_future.GetCallback());
  EXPECT_THAT(search_future.Get(), IsEmpty());
}

TEST_F(ContextHubServiceTest,
       SaveMemoryBankEntry_TabNotFoundFallbackWhenSyncFlagEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kContextHub, features::kMemoryBanks,
                            features::kContextHubTabContextSyncStorage},
      /*disabled_features=*/{features::kContextHubDatabaseStorage});
  const GURL example_url = GURL("https://nonexistent-tab.example.com");

  EXPECT_CALL(mock_page_content_extraction_service_,
              GetExtractedPageContentAndEligibilityForPageAsync(_, _, _))
      .Times(0);

  base::test::TestFuture<bool> save_future;
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, example_url, "Title", "Given text"),
      save_future.GetCallback());
  EXPECT_TRUE(save_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> get_entries_future;
  service_.GetAllEntries(get_entries_future.GetCallback());
  auto entries = get_entries_future.Get();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].url, example_url);
  EXPECT_FALSE(entries[0].selected_text.has_value());
}

TEST_F(ContextHubServiceTest, MemoryBankObserverNotified) {
  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  EXPECT_CALL(observer,
              OnMemoryBankEntryAdded(AllOf(
                  Field(&MemoryBankEntry::tab_title, "Title"),
                  Field(&MemoryBankEntry::url, GURL("https://example.com")))));
  base::test::TestFuture<bool> save_future;
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, GURL("https://example.com"),
                      "Title", "Page text"),
      save_future.GetCallback());
  EXPECT_TRUE(save_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> get_entries_future;
  service_.GetAllEntries(get_entries_future.GetCallback());
  auto entries = get_entries_future.Get();
  ASSERT_EQ(1u, entries.size());
  int64_t id = entries[0].id;

  EXPECT_CALL(observer,
              OnMemoryBankEntryUpdated(
                  id, ElementsAre("tag1"),
                  testing::Optional(std::string("Updated Note")),
                  testing::Optional(std::string("Updated Collection"))));
  base::test::TestFuture<bool> update_future;
  service_.UpdateMemoryBankEntryAnnotations(id, {"tag1"}, "Updated Note",
                                            "Updated Collection",
                                            update_future.GetCallback());
  EXPECT_TRUE(update_future.Get());

  EXPECT_CALL(observer, OnMemoryBankEntriesDeleted(ElementsAre(id)));
  base::test::TestFuture<bool> delete_future;
  service_.DeleteEntries({id}, delete_future.GetCallback());
  EXPECT_TRUE(delete_future.Get());
}

TEST_F(ContextHubServiceTest, GroupTabs_NoTabs) {
  base::test::TestFuture<std::vector<TabGroupEntry>, std::vector<TabData>,
                         std::string>
      future;
  service_.GroupTabs({}, "",
                     future.GetCallback<std::vector<TabGroupEntry>,
                                        std::vector<TabData>, std::string>());
  auto [groups, ungrouped_tabs, text_response] = future.Take();
  EXPECT_TRUE(groups.empty());
  EXPECT_TRUE(ungrouped_tabs.empty());
  EXPECT_TRUE(text_response.empty());
}

TEST_F(ContextHubServiceTest, GroupTabs_WithTabs) {
  std::vector<TabData> input_tabs = {
      {1, "Tab 1", GURL("https://example1.com")},
      {2, "Tab 2", GURL("https://example2.com")},
      {3, "Tab 3", GURL("https://example3.com")},
      {4, "Tab 4", GURL("https://example4.com")},
      {5, "Tab 5", GURL("https://example5.com")}};

  optimization_guide::proto::ContextHubResponse response;
  optimization_guide::proto::GroupResponse* group_response =
      response.mutable_group_response();
  group_response->set_text_response("Grouped tabs into 2 groups.");
  *group_response->add_minimal_tab_groups() =
      CreateMinimalTabGroup("Group 1", {1, 2});
  *group_response->add_minimal_tab_groups() =
      CreateMinimalTabGroup("Group 2", {3, 4});
  ExpectModelExecution(response);

  base::test::TestFuture<std::vector<TabGroupEntry>, std::vector<TabData>,
                         std::string>
      future;
  service_.GroupTabs(std::move(input_tabs), "",
                     future.GetCallback<std::vector<TabGroupEntry>,
                                        std::vector<TabData>, std::string>());
  auto [groups, ungrouped_tabs, text_response] = future.Take();

  ASSERT_EQ(groups.size(), 2u);
  EXPECT_EQ(groups[0].label, "Group 1");
  ASSERT_EQ(groups[0].tabs.size(), 2u);
  EXPECT_EQ(groups[0].tabs[0].id, 1);
  EXPECT_EQ(groups[0].tabs[1].id, 2);

  EXPECT_EQ(groups[1].label, "Group 2");
  ASSERT_EQ(groups[1].tabs.size(), 2u);
  EXPECT_EQ(groups[1].tabs[0].id, 3);
  EXPECT_EQ(groups[1].tabs[1].id, 4);

  ASSERT_EQ(ungrouped_tabs.size(), 1u);
  EXPECT_EQ(ungrouped_tabs[0].id, 5);

  EXPECT_EQ(text_response, "Grouped tabs into 2 groups.");

  auto history = service_.GetTabGroupChatHistory();
  ASSERT_EQ(history.size(), 1u);
  EXPECT_EQ(history[0].role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  EXPECT_EQ(history[0].message_content(), "Grouped tabs into 2 groups.");

  base::test::TestFuture<std::vector<TabGroupEntry>> stored_groups_future;
  service_.GetTabGroups(stored_groups_future.GetCallback());
  EXPECT_THAT(
      stored_groups_future.Get(),
      ElementsAre(
          FieldsAre(testing::Ne(""), "Group 1", ElementsAre(1, 2), _,
                    testing::Ne(base::Time()), testing::Ne(base::Time())),
          FieldsAre(testing::Ne(""), "Group 2", ElementsAre(3, 4), _,
                    testing::Ne(base::Time()), testing::Ne(base::Time()))));
}

TEST_F(ContextHubServiceTest, GroupTabs_WithConfirmedGroupsPayload) {
  tab_groups::SavedTabGroup confirmed_group(
      u"Confirmed Group", tab_groups::TabGroupColorId::kBlue, {},
      /*position=*/std::nullopt);
  confirmed_group.SetLocalGroupId(tab_groups::test::GenerateRandomTabGroupID());
  tab_groups::SavedTabGroupTab confirmed_tab1(
      GURL("https://example1.com"), u"Tab 1", confirmed_group.saved_guid(),
      /*position=*/0, /*saved_tab_guid=*/std::nullopt, /*local_tab_id=*/1);
  tab_groups::SavedTabGroupTab confirmed_tab2(
      GURL("https://example2.com"), u"Tab 2", confirmed_group.saved_guid(),
      /*position=*/1, /*saved_tab_guid=*/std::nullopt, /*local_tab_id=*/2);
  confirmed_group.AddTabLocally(confirmed_tab1);
  confirmed_group.AddTabLocally(confirmed_tab2);
  fake_tab_group_sync_service_.AddGroup(confirmed_group);

  std::vector<TabData> ungrouped_tabs = {
      {3, "Tab 3", GURL("https://example3.com")},
      {4, "Tab 4", GURL("https://example4.com")}};

  optimization_guide::proto::ContextHubRequest captured_request;
  ExpectModelExecution(CreateSingleGroupResponse("Regrouped", {1, 3}),
                       &captured_request);

  base::test::TestFuture<std::vector<TabGroupEntry>, std::vector<TabData>,
                         std::string>
      future;
  service_.GroupTabs(std::move(ungrouped_tabs), "regroup",
                     future.GetCallback<std::vector<TabGroupEntry>,
                                        std::vector<TabData>, std::string>());
  auto [groups, ungrouped, text_response] = future.Take();

  EXPECT_EQ(captured_request.user_command(), "regroup");
  EXPECT_EQ(captured_request.entry_items_size(), 4);
  ASSERT_EQ(captured_request.pre_existing_tab_groups_size(), 1);
  EXPECT_EQ(captured_request.pre_existing_tab_groups(0).label(),
            "Confirmed Group");
  EXPECT_EQ(captured_request.pre_existing_tab_groups(0).group_id(),
            confirmed_group.saved_guid().AsLowercaseString());
  ASSERT_EQ(captured_request.pre_existing_tab_groups(0).tab_ids_size(), 2);
  EXPECT_EQ(captured_request.pre_existing_tab_groups(0).tab_ids(0), 1);
  EXPECT_EQ(captured_request.pre_existing_tab_groups(0).tab_ids(1), 2);

  ASSERT_EQ(groups.size(), 1u);
  EXPECT_EQ(groups[0].label, "Regrouped");
  ASSERT_EQ(groups[0].tabs.size(), 2u);
  EXPECT_EQ(groups[0].tabs[0].id, 1);
  EXPECT_EQ(groups[0].tabs[1].id, 3);

  ASSERT_EQ(ungrouped.size(), 2u);
  EXPECT_EQ(ungrouped[0].id, 4);
  EXPECT_EQ(ungrouped[1].id, 2);
}

TEST_F(ContextHubServiceTest, GroupTabs_MESError) {
  std::vector<TabData> input_tabs = {
      {1, "Tab 1", GURL("https://example1.com")},
      {2, "Tab 2", GURL("https://example2.com")}};

  ExpectEmptyModelExecutionResult();

  base::test::TestFuture<std::vector<TabGroupEntry>, std::vector<TabData>,
                         std::string>
      future;
  service_.GroupTabs(std::move(input_tabs), "",
                     future.GetCallback<std::vector<TabGroupEntry>,
                                        std::vector<TabData>, std::string>());
  auto [groups, ungrouped_tabs, text_response] = future.Take();

  EXPECT_TRUE(groups.empty());
  ASSERT_EQ(ungrouped_tabs.size(), 2u);
  EXPECT_EQ(ungrouped_tabs[0].id, 1);
  EXPECT_EQ(ungrouped_tabs[1].id, 2);
  EXPECT_TRUE(text_response.empty());

  ExpectModelExecutionError(
      optimization_guide::OptimizationGuideModelExecutionError::
          ModelExecutionError::kRequestThrottled);

  base::test::TestFuture<std::vector<TabGroupEntry>, std::vector<TabData>,
                         std::string>
      throttled_future;
  service_.GroupTabs(
      std::move(ungrouped_tabs), "",
      throttled_future.GetCallback<std::vector<TabGroupEntry>,
                                   std::vector<TabData>, std::string>());
  auto [throttled_groups, throttled_ungrouped, throttled_text] =
      throttled_future.Take();

  EXPECT_TRUE(throttled_groups.empty());
  EXPECT_EQ(throttled_text,
            "Unable to group tabs due to high server load. Please try again "
            "later.");
}

TEST_F(ContextHubServiceTest, ReplaceTabGroups_ReplacesExisting) {
  TabGroupEntry old_group;
  old_group.label = "Old";
  old_group.tab_ids = {1, 2};
  base::test::TestFuture<void> seed_future;
  service_.ReplaceTabGroups({old_group}, seed_future.GetCallback());
  ASSERT_TRUE(seed_future.Wait());

  TabGroupEntry group_a;
  group_a.label = "A";
  group_a.tab_ids = {3, 4};
  group_a.tabs = {{3, "Tab 3", GURL("https://example3.com")},
                  {4, "Tab 4", GURL("https://example4.com")}};
  TabGroupEntry group_b;
  group_b.label = "B";
  group_b.tab_ids = {5};
  base::test::TestFuture<void> replace_future;
  service_.ReplaceTabGroups({group_a, group_b}, replace_future.GetCallback());
  ASSERT_TRUE(replace_future.Wait());

  base::test::TestFuture<std::vector<TabGroupEntry>> stored_groups_future;
  service_.GetTabGroups(stored_groups_future.GetCallback());
  EXPECT_THAT(
      stored_groups_future.Get(),
      ElementsAre(
          FieldsAre(testing::Ne(""), "A", ElementsAre(3, 4),
                    ElementsAre(FieldsAre(3, "Tab 3", _, _, _),
                                FieldsAre(4, "Tab 4", _, _, _)),
                    testing::Ne(base::Time()), testing::Ne(base::Time())),
          FieldsAre(testing::Ne(""), "B", ElementsAre(5), IsEmpty(),
                    testing::Ne(base::Time()), testing::Ne(base::Time()))));
}

TEST_F(ContextHubServiceTest, ReplaceTabGroups_EmptyClearsStore) {
  TabGroupEntry group;
  group.label = "Group";
  group.tab_ids = {1, 2};
  base::test::TestFuture<void> seed_future;
  service_.ReplaceTabGroups({group}, seed_future.GetCallback());
  ASSERT_TRUE(seed_future.Wait());

  base::test::TestFuture<void> replace_future;
  service_.ReplaceTabGroups({}, replace_future.GetCallback());
  ASSERT_TRUE(replace_future.Wait());

  base::test::TestFuture<std::vector<TabGroupEntry>> stored_groups_future;
  service_.GetTabGroups(stored_groups_future.GetCallback());
  EXPECT_TRUE(stored_groups_future.Get().empty());
}

TEST_F(ContextHubServiceTest, ReplaceTabGroups_NullStore) {
  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service_, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      /*tab_group_store=*/nullptr,
      /*context_hub_backend=*/nullptr,
      /*auto_todos_store=*/nullptr,
      /*model_broker_client=*/nullptr);

  TabGroupEntry group;
  group.label = "Group";
  group.tab_ids = {1, 2};
  base::test::TestFuture<void> replace_future;
  service.ReplaceTabGroups({group}, replace_future.GetCallback());
  EXPECT_TRUE(replace_future.Wait());

  base::test::TestFuture<std::vector<TabGroupEntry>> stored_groups_future;
  service.GetTabGroups(stored_groups_future.GetCallback());
  EXPECT_TRUE(stored_groups_future.Get().empty());
}

TEST_F(ContextHubServiceTest, AddAndGetTabGroupChatHistory) {
  service_.AddTabGroupChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_USER, "User message");
  task_environment_.FastForwardBy(base::Milliseconds(1));
  service_.AddTabGroupChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT,
      "Assistant reply");

  auto history = service_.GetTabGroupChatHistory();
  ASSERT_EQ(history.size(), 2u);
  EXPECT_EQ(history[0].role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_USER);
  EXPECT_EQ(history[0].message_content(), "User message");
  EXPECT_EQ(history[1].role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  EXPECT_EQ(history[1].message_content(), "Assistant reply");
}

TEST_F(ContextHubServiceTest, ChatHistory_LRUEviction) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      browser::context_hub::mojom::kAutoTabGroups,
      {{features::kMaxTabGroupChatHistoryTurns.name, "3"}});
  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service_, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      std::make_unique<InMemoryTabGroupStore>(),
      /*context_hub_backend=*/nullptr,
      std::make_unique<InMemoryAutoTodosStore>(),
      /*model_broker_client=*/nullptr);

  for (size_t i = 0; i < 4; ++i) {
    service.AddTabGroupChatHistoryTurn(
        optimization_guide::proto::ChatHistoryTurn::ROLE_USER,
        "Message " + base::NumberToString(i));
    task_environment_.FastForwardBy(base::Milliseconds(1));
  }

  auto history = service.GetTabGroupChatHistory();
  ASSERT_EQ(history.size(), 3u);
  // Oldest turn (Message 0) should be evicted.
  EXPECT_EQ(history.front().message_content(), "Message 1");
  EXPECT_EQ(history.back().message_content(), "Message 3");
}

TEST_F(ContextHubServiceTest, ChatHistory_Clear) {
  service_.AddTabGroupChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_USER, "Message");
  EXPECT_EQ(service_.GetTabGroupChatHistory().size(), 1u);

  service_.ClearTabGroupChatHistory();
  EXPECT_TRUE(service_.GetTabGroupChatHistory().empty());
}

TEST_F(ContextHubServiceTest, AutoTabGroupsPreferences_DefaultsWhenUnset) {
  EXPECT_FALSE(profile_.GetPrefs()->HasPrefPath(
      prefs::kContextHubAutoTabGroupsPreferences));
  const std::string effective = service_.GetEffectiveAutoTabGroupsPreferences();
  EXPECT_FALSE(effective.empty());
  EXPECT_NE(effective.find("Group tabs by task"), std::string::npos);
}

TEST_F(ContextHubServiceTest, AutoTabGroupsPreferences_SetTrimsAndNotifies) {
  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);
  EXPECT_CALL(observer,
              OnAutoTabGroupsPreferencesChanged(
                  "- Keep shopping tabs together.",
                  browser::context_hub::mojom::PreferencesChangeSource::kUser));

  EXPECT_TRUE(service_.SetAutoTabGroupsPreferences(
      "  - Keep shopping tabs together.\n\n"));
  EXPECT_EQ(profile_.GetPrefs()->GetString(
                prefs::kContextHubAutoTabGroupsPreferences),
            "- Keep shopping tabs together.");
  EXPECT_EQ(service_.GetEffectiveAutoTabGroupsPreferences(),
            "- Keep shopping tabs together.");
}

TEST_F(ContextHubServiceTest,
       AutoTabGroupsPreferences_SetEmptyResetsToDefault) {
  ASSERT_TRUE(service_.SetAutoTabGroupsPreferences("first"));

  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);
  // Observers always receive the effective text, i.e. the defaults again.
  std::string notified;
  EXPECT_CALL(
      observer,
      OnAutoTabGroupsPreferencesChanged(
          _, browser::context_hub::mojom::PreferencesChangeSource::kUser))
      .WillOnce(
          [&notified](const std::string& text,
                      browser::context_hub::mojom::PreferencesChangeSource) {
            notified = text;
          });

  EXPECT_TRUE(service_.SetAutoTabGroupsPreferences("   "));
  EXPECT_FALSE(profile_.GetPrefs()->HasPrefPath(
      prefs::kContextHubAutoTabGroupsPreferences));
  EXPECT_EQ(notified, service_.GetEffectiveAutoTabGroupsPreferences());
}

TEST_F(ContextHubServiceTest, AutoTabGroupsPreferences_RejectsOverByteCap) {
  PrefService* prefs = profile_.GetPrefs();
  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);
  EXPECT_CALL(observer, OnAutoTabGroupsPreferencesChanged(_, _)).Times(0);

  // Exactly at the cap is accepted; one byte over is rejected.
  const std::string at_cap(
      ContextHubService::kMaxAutoTabGroupsPreferencesLength, 'a');
  EXPECT_CALL(
      observer,
      OnAutoTabGroupsPreferencesChanged(
          at_cap, browser::context_hub::mojom::PreferencesChangeSource::kUser));
  EXPECT_TRUE(service_.SetAutoTabGroupsPreferences(at_cap));

  EXPECT_FALSE(service_.SetAutoTabGroupsPreferences(at_cap + "b"));
  EXPECT_EQ(prefs->GetString(prefs::kContextHubAutoTabGroupsPreferences),
            at_cap);

  // The cap is measured in bytes, not characters: 2000 three-byte characters
  // are 6000 bytes.
  std::string multibyte;
  for (int i = 0; i < 2000; ++i) {
    multibyte += "\u65E5";  // 日 (3 bytes in UTF-8)
  }
  EXPECT_FALSE(service_.SetAutoTabGroupsPreferences(multibyte));
  EXPECT_EQ(prefs->GetString(prefs::kContextHubAutoTabGroupsPreferences),
            at_cap);
}

TEST_F(ContextHubServiceTest, AutoTabGroupsPreferences_SavedInProfilePref) {
  PrefService* prefs = profile_.GetPrefs();
  ASSERT_TRUE(service_.SetAutoTabGroupsPreferences("  - Group by project.  "));
  EXPECT_EQ(prefs->GetString(prefs::kContextHubAutoTabGroupsPreferences),
            "- Group by project.");

  // A reset removes the user value rather than storing an empty string.
  ASSERT_TRUE(service_.SetAutoTabGroupsPreferences(""));
  EXPECT_FALSE(prefs->HasPrefPath(prefs::kContextHubAutoTabGroupsPreferences));
}

TEST_F(ContextHubServiceTest, AutoTabGroupsPreferences_ReadFromProfilePref) {
  profile_.GetPrefs()->SetString(prefs::kContextHubAutoTabGroupsPreferences,
                                 "- Keep work and personal apart.");
  // No asynchronous load: the stored document is available immediately.
  EXPECT_EQ(service_.GetEffectiveAutoTabGroupsPreferences(),
            "- Keep work and personal apart.");
}

TEST_F(ContextHubServiceTest,
       AutoTabGroupsPreferences_ClearedWhenFeatureDisabled) {
  profile_.GetPrefs()->SetString(prefs::kContextHubAutoTabGroupsPreferences,
                                 "- Left over from the experiment.");
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      browser::context_hub::mojom::kAutoTabGroups);

  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service_, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      /*tab_group_store=*/nullptr,
      /*context_hub_backend=*/nullptr,
      std::make_unique<InMemoryAutoTodosStore>(),
      /*model_broker_client=*/nullptr);
  EXPECT_FALSE(profile_.GetPrefs()->HasPrefPath(
      prefs::kContextHubAutoTabGroupsPreferences));
  EXPECT_FALSE(service.SetAutoTabGroupsPreferences("- Should not be stored."));
  EXPECT_FALSE(profile_.GetPrefs()->HasPrefPath(
      prefs::kContextHubAutoTabGroupsPreferences));
}

// The built-in defaults are display-only: they are never written to the pref,
// and a stored document is handed back verbatim by a freshly constructed
// service. A later release that ships different defaults therefore cannot
// overwrite what the user (or refinement) saved.
TEST_F(ContextHubServiceTest,
       AutoTabGroupsPreferences_StoredDocumentIsIndependentOfDefaults) {
  PrefService* prefs = profile_.GetPrefs();
  // Reading the effective document does not persist the defaults.
  const std::string defaults = service_.GetEffectiveAutoTabGroupsPreferences();
  ASSERT_FALSE(defaults.empty());
  EXPECT_FALSE(prefs->HasPrefPath(prefs::kContextHubAutoTabGroupsPreferences));

  constexpr char kStored[] = "- Keep groups to at most 5 tabs.";
  ASSERT_TRUE(service_.SetAutoTabGroupsPreferences(kStored));
  EXPECT_NE(kStored, defaults);

  // Simulate a restart: a new service instance (whose defaults may differ from
  // the ones in effect when the document was saved) must neither rewrite the
  // pref nor fall back to the defaults.
  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service_, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      /*tab_group_store=*/nullptr,
      /*context_hub_backend=*/nullptr,
      std::make_unique<InMemoryAutoTodosStore>(),
      /*model_broker_client=*/nullptr);
  EXPECT_EQ(prefs->GetString(prefs::kContextHubAutoTabGroupsPreferences),
            kStored);
  EXPECT_EQ(service.GetEffectiveAutoTabGroupsPreferences(), kStored);
}

TEST_F(ContextHubServiceTest, GroupTabs_SendsRawUserCommandOnly) {
  ASSERT_TRUE(
      service_.SetAutoTabGroupsPreferences("- Keep shopping tabs together."));

  optimization_guide::proto::ContextHubRequest captured_request;
  ExpectModelExecution(CreateSingleGroupResponse("Work", {1, 2}),
                       &captured_request);

  std::vector<TabData> input_tabs = {
      {1, "Tab 1", GURL("https://example1.com")},
      {2, "Tab 2", GURL("https://example2.com")}};
  base::test::TestFuture<std::vector<TabGroupEntry>, std::vector<TabData>,
                         std::string>
      future;
  service_.GroupTabs(std::move(input_tabs), "  regroup  ",
                     future.GetCallback<std::vector<TabGroupEntry>,
                                        std::vector<TabData>, std::string>());
  ASSERT_TRUE(future.Wait());

  // Preferences never leak into the command; they travel in their own field.
  EXPECT_EQ(captured_request.user_command(), "regroup");
  EXPECT_EQ(captured_request.auto_tab_groups_preferences(),
            "- Keep shopping tabs together.");
  const std::vector<optimization_guide::proto::ChatHistoryTurn> history =
      service_.GetTabGroupChatHistory();
  ASSERT_FALSE(history.empty());
  EXPECT_EQ(history[0].message_content(), "regroup");
}

TEST_F(ContextHubServiceTest, GroupTabs_SendsPreferencesOnlyWhenStored) {
  // Nothing stored: the defaults are shown to the user but never sent.
  optimization_guide::proto::ContextHubRequest first_request;
  ExpectModelExecution(CreateSingleGroupResponse("Work", {1, 2}),
                       &first_request);
  base::test::TestFuture<std::vector<TabGroupEntry>, std::vector<TabData>,
                         std::string>
      first;
  service_.GroupTabs({{1, "Tab 1", GURL("https://example1.com")},
                      {2, "Tab 2", GURL("https://example2.com")}},
                     "",
                     first.GetCallback<std::vector<TabGroupEntry>,
                                       std::vector<TabData>, std::string>());
  ASSERT_TRUE(first.Wait());
  EXPECT_FALSE(first_request.has_auto_tab_groups_preferences());

  ASSERT_TRUE(
      service_.SetAutoTabGroupsPreferences("- Keep groups to at most 5 tabs."));

  optimization_guide::proto::ContextHubRequest second_request;
  ExpectModelExecution(CreateSingleGroupResponse("Work", {1, 2}),
                       &second_request);
  base::test::TestFuture<std::vector<TabGroupEntry>, std::vector<TabData>,
                         std::string>
      second;
  service_.GroupTabs({{1, "Tab 1", GURL("https://example1.com")},
                      {2, "Tab 2", GURL("https://example2.com")}},
                     "",
                     second.GetCallback<std::vector<TabGroupEntry>,
                                        std::vector<TabData>, std::string>());
  ASSERT_TRUE(second.Wait());
  EXPECT_EQ(second_request.auto_tab_groups_preferences(),
            "- Keep groups to at most 5 tabs.");
}

// Fixture helpers for the refinement tests: run one session (default
// grouping, then an optional follow-up prompt) so that suggestions exist and
// the chat history reflects it.
class ContextHubServiceRefinementTest : public ContextHubServiceTest {
 protected:
  static optimization_guide::proto::ContextHubResponse RefinementResponse(
      std::string_view preferences) {
    optimization_guide::proto::ContextHubResponse response;
    response.mutable_auto_tab_groups_preference_refinement_response()
        ->set_preferences(preferences);
    return response;
  }

  // The stored document; empty when the defaults apply.
  std::string StoredPreferences() {
    return profile_.GetPrefs()->GetString(
        prefs::kContextHubAutoTabGroupsPreferences);
  }

  void RunSession(const std::string& follow_up_prompt,
                  std::string_view assistant_text_response = "") {
    optimization_guide::proto::ContextHubResponse response =
        CreateSingleGroupResponse("Work", {1, 2});
    if (!assistant_text_response.empty()) {
      response.mutable_group_response()->set_text_response(
          assistant_text_response);
    }
    ExpectModelExecution(response, &grouping_request_);
    base::test::TestFuture<std::vector<TabGroupEntry>, std::vector<TabData>,
                           std::string>
        future;
    service_.GroupTabs({{1, "Tab 1", GURL("https://example1.com")},
                        {2, "Tab 2", GURL("https://example2.com")}},
                       follow_up_prompt,
                       future.GetCallback<std::vector<TabGroupEntry>,
                                          std::vector<TabData>, std::string>());
    ASSERT_TRUE(future.Wait());
  }

  void ExpectRefinementResult(
      optimization_guide::OptimizationGuideModelExecutionResult result,
      optimization_guide::proto::ContextHubRequest* captured = nullptr) {
    refinement_done_.Clear();
    await_refinement_ = true;
    EXPECT_CALL(
        mock_remote_model_executor_,
        ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kContextHub,
                     _, _, _))
        .WillOnce([this, result = std::move(result), captured](
                      optimization_guide::ModelBasedCapabilityKey,
                      const google::protobuf::MessageLite& metadata,
                      const optimization_guide::ModelExecutionOptions&,
                      optimization_guide::
                          OptimizationGuideModelExecutionResultCallback
                              callback) mutable {
          const optimization_guide::proto::ContextHubRequest* request =
              AsContextHubRequest(metadata);
          if (captured && request) {
            *captured = *request;
          }
          base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE, base::BindOnce(std::move(callback), std::move(result),
                                        /*log_entry=*/nullptr)
                             .Then(refinement_done_.GetCallback()));
        })
        .RetiresOnSaturation();
  }

  void ExpectRefinement(
      optimization_guide::proto::ContextHubRequest* captured,
      const optimization_guide::proto::ContextHubResponse& response) {
    ExpectRefinementResult(WrapContextHubResponse(response), captured);
  }

  void CapturePendingRefinement(
      optimization_guide::OptimizationGuideModelExecutionResultCallback*
          pending) {
    await_refinement_ = false;
    EXPECT_CALL(
        mock_remote_model_executor_,
        ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kContextHub,
                     _, _, _))
        .WillOnce(
            [pending](optimization_guide::ModelBasedCapabilityKey,
                      const google::protobuf::MessageLite&,
                      const optimization_guide::ModelExecutionOptions&,
                      optimization_guide::
                          OptimizationGuideModelExecutionResultCallback cb) {
              *pending = std::move(cb);
            })
        .RetiresOnSaturation();
  }

  bool ConfirmAllTabGroups() {
    base::test::TestFuture<bool, std::vector<base::Uuid>> future;
    service_.ConfirmAllTabGroups(future.GetCallback());
    const bool ok = std::get<0>(future.Take());
    if (await_refinement_) {
      await_refinement_ = false;
      EXPECT_TRUE(refinement_done_.Wait());
    }
    return ok;
  }

  // The GROUPING request of the most recent `RunSession()`; not asserted on.
  optimization_guide::proto::ContextHubRequest grouping_request_;
  base::test::TestFuture<void> refinement_done_;
  bool await_refinement_ = false;
};

TEST_F(ContextHubServiceRefinementTest, CreateGroups_RefinesAndStores) {
  RunSession("keep work and personal separate");
  ASSERT_EQ(service_.GetTabGroupChatHistory().size(), 1u);

  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);
  // The UI is told this was a refinement, not a user save.
  EXPECT_CALL(
      observer,
      OnAutoTabGroupsPreferencesChanged(
          "- Keep work and personal tabs apart.",
          browser::context_hub::mojom::PreferencesChangeSource::kRefinement));

  optimization_guide::proto::ContextHubRequest request;
  ExpectRefinement(
      &request, RefinementResponse("  - Keep work and personal tabs apart.\n"));
  ASSERT_TRUE(ConfirmAllTabGroups());

  EXPECT_EQ(request.request_type(),
            optimization_guide::proto::
                CONTEXT_HUB_REQUEST_TYPE_AUTO_TAB_GROUPS_PREFERENCE_REFINEMENT);
  ASSERT_EQ(request.chat_history_size(), 1);
  EXPECT_EQ(request.chat_history(0).message_content(),
            "keep work and personal separate");
  // The whole effective document goes in: nothing was stored, so the
  // defaults.
  EXPECT_NE(request.auto_tab_groups_preferences().find("Group tabs by task"),
            std::string::npos);
  EXPECT_EQ(request.entry_items_size(), 0);

  EXPECT_EQ(StoredPreferences(), "- Keep work and personal tabs apart.");
  // Creating groups ended the session.
  EXPECT_TRUE(service_.GetTabGroupChatHistory().empty());
}

TEST_F(ContextHubServiceRefinementTest,
       CreateGroups_RefinesExistingStoredPreferences) {
  ASSERT_TRUE(service_.SetAutoTabGroupsPreferences("- Existing."));
  RunSession("also keep shopping tabs together");

  optimization_guide::proto::ContextHubRequest request;
  ExpectRefinement(
      &request,
      RefinementResponse("- Existing.\n- Keep shopping tabs together."));
  ASSERT_TRUE(ConfirmAllTabGroups());

  EXPECT_EQ(request.auto_tab_groups_preferences(), "- Existing.");
  EXPECT_EQ(StoredPreferences(), "- Existing.\n- Keep shopping tabs together.");
}

TEST_F(ContextHubServiceRefinementTest,
       CreateGroups_PreservesMultiTurnChatHistoryOrder) {
  RunSession(/*follow_up_prompt=*/"",
             /*assistant_text_response=*/"Grouped into Work.");
  RunSession(/*follow_up_prompt=*/"split personal out",
             /*assistant_text_response=*/"Split Personal from Work.");

  optimization_guide::proto::ContextHubRequest request;
  ExpectRefinement(&request,
                   RefinementResponse("- Keep work and personal apart."));
  ASSERT_TRUE(ConfirmAllTabGroups());

  ASSERT_EQ(request.chat_history_size(), 3);
  EXPECT_EQ(request.chat_history(0).role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  EXPECT_EQ(request.chat_history(0).message_content(), "Grouped into Work.");
  EXPECT_EQ(request.chat_history(1).role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_USER);
  EXPECT_EQ(request.chat_history(1).message_content(), "split personal out");
  EXPECT_EQ(request.chat_history(2).role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  EXPECT_EQ(request.chat_history(2).message_content(),
            "Split Personal from Work.");
}

TEST_F(ContextHubServiceRefinementTest, CreateGroups_NoPromptNoRefinement) {
  RunSession("");
  // Only the assistant's turn (if any) is in the history: nothing to learn.
  EXPECT_CALL(mock_remote_model_executor_, ExecuteModel(_, _, _, _)).Times(0);
  ASSERT_TRUE(ConfirmAllTabGroups());
  EXPECT_TRUE(service_.GetTabGroupChatHistory().empty());
  EXPECT_EQ(StoredPreferences(), "");
}

TEST_F(ContextHubServiceRefinementTest, CreateGroups_NoGroupsEndsSession) {
  service_.AddTabGroupChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_USER, "hello");
  EXPECT_CALL(mock_remote_model_executor_, ExecuteModel(_, _, _, _)).Times(0);
  ASSERT_TRUE(ConfirmAllTabGroups());
  // No group was created, so there is no acceptance to learn from, but
  // "Create groups" still ends the session.
  EXPECT_TRUE(service_.GetTabGroupChatHistory().empty());
  EXPECT_EQ(StoredPreferences(), "");
}

TEST_F(ContextHubServiceRefinementTest, Refinement_UnchangedResultIsIgnored) {
  RunSession("put these two together");
  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);
  EXPECT_CALL(observer, OnAutoTabGroupsPreferencesChanged(_, _)).Times(0);

  optimization_guide::proto::ContextHubRequest request;
  ExpectRefinement(
      &request,
      RefinementResponse(service_.GetEffectiveAutoTabGroupsPreferences()));
  ASSERT_TRUE(ConfirmAllTabGroups());
  EXPECT_EQ(StoredPreferences(), "");
}

TEST_F(ContextHubServiceRefinementTest, Refinement_EmptyResultIsDropped) {
  RunSession("never more than 5 tabs");
  optimization_guide::proto::ContextHubRequest request;
  ExpectRefinement(&request, RefinementResponse("   "));
  ASSERT_TRUE(ConfirmAllTabGroups());
  EXPECT_EQ(StoredPreferences(), "");
}

TEST_F(ContextHubServiceRefinementTest, Refinement_OverCapResultIsDropped) {
  RunSession("never more than 5 tabs");
  optimization_guide::proto::ContextHubRequest request;
  ExpectRefinement(
      &request,
      RefinementResponse(std::string(
          ContextHubService::kMaxAutoTabGroupsPreferencesLength + 1, 'a')));
  ASSERT_TRUE(ConfirmAllTabGroups());
  EXPECT_EQ(StoredPreferences(), "");
}

TEST_F(ContextHubServiceRefinementTest, Refinement_StaleResultIsDropped) {
  RunSession("group by project");

  // Hold the refinement callback so the user can save in the meantime.
  optimization_guide::OptimizationGuideModelExecutionResultCallback pending;
  CapturePendingRefinement(&pending);
  ASSERT_TRUE(ConfirmAllTabGroups());
  ASSERT_TRUE(pending);

  ASSERT_TRUE(service_.SetAutoTabGroupsPreferences("- My own words."));

  std::move(pending).Run(
      WrapContextHubResponse(RefinementResponse("- Group by project.")),
      nullptr);

  EXPECT_EQ(StoredPreferences(), "- My own words.");
}

TEST_F(ContextHubServiceRefinementTest,
       Refinement_StaleResultOnResetIsDropped) {
  ASSERT_TRUE(service_.SetAutoTabGroupsPreferences("- Initial custom prefs."));
  RunSession("group by project");

  optimization_guide::OptimizationGuideModelExecutionResultCallback pending;
  CapturePendingRefinement(&pending);
  ASSERT_TRUE(ConfirmAllTabGroups());
  ASSERT_TRUE(pending);

  // Resetting to defaults while refinement is in flight also invalidates the
  // pending result.
  ASSERT_TRUE(service_.SetAutoTabGroupsPreferences(""));

  std::move(pending).Run(
      WrapContextHubResponse(RefinementResponse("- Group by project.")),
      nullptr);

  EXPECT_EQ(StoredPreferences(), "");
}

TEST_F(ContextHubServiceRefinementTest, Refinement_ErrorIsDroppedSilently) {
  RunSession("group by project");
  ExpectRefinementResult(
      optimization_guide::OptimizationGuideModelExecutionResult());
  ASSERT_TRUE(ConfirmAllTabGroups());
  EXPECT_EQ(StoredPreferences(), "");

  // No retry, but the in-flight guard was released: the next session refines
  // again.
  RunSession("group by project");
  optimization_guide::proto::ContextHubRequest request;
  ExpectRefinement(&request, RefinementResponse("- Group by project."));
  ASSERT_TRUE(ConfirmAllTabGroups());
  EXPECT_EQ(StoredPreferences(), "- Group by project.");
}

TEST_F(ContextHubServiceRefinementTest, Refinement_SingleInFlight) {
  RunSession("group by project");
  optimization_guide::OptimizationGuideModelExecutionResultCallback pending;
  CapturePendingRefinement(&pending);
  ASSERT_TRUE(ConfirmAllTabGroups());
  ASSERT_TRUE(pending);

  // A second session that ends while the first refinement is pending makes
  // no second call.
  RunSession("and keep shopping apart");
  EXPECT_CALL(mock_remote_model_executor_, ExecuteModel(_, _, _, _)).Times(0);
  ASSERT_TRUE(ConfirmAllTabGroups());
}

TEST_F(ContextHubServiceTest, DeleteAllTabGroups) {
  std::vector<TabData> input_tabs = {
      {1, "Tab 1", GURL("https://example1.com")},
      {2, "Tab 2", GURL("https://example2.com")}};

  ExpectModelExecution(CreateSingleGroupResponse("Group 1", {1, 2}));

  base::test::TestFuture<std::vector<TabGroupEntry>, std::vector<TabData>,
                         std::string>
      future;
  service_.GroupTabs(std::move(input_tabs), "",
                     future.GetCallback<std::vector<TabGroupEntry>,
                                        std::vector<TabData>, std::string>());
  EXPECT_TRUE(future.Wait());

  base::test::TestFuture<std::vector<TabGroupEntry>> stored_groups_future;
  service_.GetTabGroups(stored_groups_future.GetCallback());
  EXPECT_FALSE(stored_groups_future.Get().empty());

  base::test::TestFuture<void> delete_future;
  service_.DeleteAllTabGroups(delete_future.GetCallback());
  EXPECT_TRUE(delete_future.Wait());

  base::test::TestFuture<std::vector<TabGroupEntry>> stored_groups_future2;
  service_.GetTabGroups(stored_groups_future2.GetCallback());
  EXPECT_TRUE(stored_groups_future2.Get().empty());
}

TEST_F(ContextHubServiceTest, ClearTodoFeedbacks) {
  auto feedback = browser::context_hub::mojom::AutoTodoItemFeedback::New();
  feedback->todo_id = "todo_1";
  feedback->liked = true;

  // Add a feedback item.
  service_.SetTodoFeedback(std::move(feedback));
  EXPECT_EQ(1u, service_.GetTodoFeedbacks().size());

  // Clear all feedback items and verify that they are cleared.
  service_.ClearTodoFeedbacks();
  EXPECT_TRUE(service_.GetTodoFeedbacks().empty());
}

TEST_F(ContextHubServiceTest, DeleteTodoFeedback) {
  auto feedback1 = browser::context_hub::mojom::AutoTodoItemFeedback::New();
  feedback1->todo_id = "todo_1";
  feedback1->liked = true;

  auto feedback2 = browser::context_hub::mojom::AutoTodoItemFeedback::New();
  feedback2->todo_id = "todo_2";
  feedback2->liked = false;

  // Add two feedback items.
  service_.SetTodoFeedback(std::move(feedback1));
  service_.SetTodoFeedback(std::move(feedback2));
  EXPECT_EQ(2u, service_.GetTodoFeedbacks().size());

  // Clear one feedback item and verify that it is cleared.
  service_.DeleteTodoFeedback("todo_1");

  auto feedbacks = service_.GetTodoFeedbacks();
  ASSERT_EQ(1u, feedbacks.size());
  EXPECT_EQ("todo_2", feedbacks[0]->todo_id);
  EXPECT_FALSE(feedbacks[0]->liked);
}

TEST_F(ContextHubServiceTest, SetTopicFeedback_RoundTripsAllFields) {
  auto expected = MakeTopicFeedback("topic_1");
  service_.SetTopicFeedback(expected.Clone());

  auto feedbacks = service_.GetTopicFeedbacks();
  ASSERT_EQ(1u, feedbacks.size());
  EXPECT_TRUE(mojo::Equals(expected, feedbacks[0]));
}

TEST_F(ContextHubServiceTest, SetTopicFeedback_OmitsOptionalFields) {
  auto expected = browser::context_hub::mojom::TopicFeedback::New();
  expected->id = "topic_1";
  expected->snapshot = browser::context_hub::mojom::TopicSnapshot::New(
      "Title", /*emoji=*/"", /*overview=*/"", std::vector<base::Time>(),
      base::Time::Now());
  service_.SetTopicFeedback(expected.Clone());

  auto feedbacks = service_.GetTopicFeedbacks();
  ASSERT_EQ(1u, feedbacks.size());
  EXPECT_TRUE(mojo::Equals(expected, feedbacks[0]));
  EXPECT_EQ(browser::context_hub::mojom::TopicRating::kUnrated,
            feedbacks[0]->rating);
  EXPECT_TRUE(feedbacks[0]->comment.empty());
  EXPECT_TRUE(feedbacks[0]->duplicate_of.is_null());
}

TEST_F(ContextHubServiceTest, SetTopicFeedback_IgnoresInvalid) {
  service_.SetTopicFeedback(nullptr);
  service_.SetTopicFeedback(MakeTopicFeedback(/*topic_id=*/""));
  EXPECT_TRUE(service_.GetTopicFeedbacks().empty());
}

TEST_F(ContextHubServiceTest, SetTopicFeedback_StampsTimeRated) {
  auto feedback = MakeTopicFeedback("topic_1");
  // A stale or forged client-side value must be replaced by the browser.
  feedback->snapshot->time_rated = base::Time::Now() - base::Days(3);
  service_.SetTopicFeedback(std::move(feedback));

  auto feedbacks = service_.GetTopicFeedbacks();
  ASSERT_EQ(1u, feedbacks.size());
  EXPECT_EQ(base::Time::Now(), feedbacks[0]->snapshot->time_rated);
}

TEST_F(ContextHubServiceTest, SetTopicFeedback_ReplacesExisting) {
  service_.SetTopicFeedback(MakeTopicFeedback("topic_1"));

  // A later rating replaces the earlier one wholesale, including the snapshot
  // and any optional fields that are now unset.
  auto updated = MakeTopicFeedback("topic_1");
  updated->snapshot->title = "Topic title (renamed)";
  updated->rating = browser::context_hub::mojom::TopicRating::kLiked;
  updated->defects.clear();
  updated->comment.clear();
  updated->duplicate_of = nullptr;
  service_.SetTopicFeedback(updated.Clone());

  auto feedbacks = service_.GetTopicFeedbacks();
  ASSERT_EQ(1u, feedbacks.size());
  EXPECT_TRUE(mojo::Equals(updated, feedbacks[0]));
}

TEST_F(ContextHubServiceTest, GetTopicFeedbacks_OrderedByTopicId) {
  service_.SetTopicFeedback(MakeTopicFeedback("topic_b"));
  service_.SetTopicFeedback(MakeTopicFeedback("topic_a"));

  auto feedbacks = service_.GetTopicFeedbacks();
  ASSERT_EQ(2u, feedbacks.size());
  EXPECT_EQ("topic_a", feedbacks[0]->id);
  EXPECT_EQ("topic_b", feedbacks[1]->id);
}

TEST_F(ContextHubServiceTest, DeleteTopicFeedback) {
  service_.SetTopicFeedback(MakeTopicFeedback("topic_1"));
  service_.SetTopicFeedback(MakeTopicFeedback("topic_2"));

  service_.DeleteTopicFeedback("topic_1");

  auto feedbacks = service_.GetTopicFeedbacks();
  ASSERT_EQ(1u, feedbacks.size());
  EXPECT_EQ("topic_2", feedbacks[0]->id);
}

TEST_F(ContextHubServiceTest, DeleteTopicFeedback_UnknownIdDoesNotTouchPref) {
  service_.SetTopicFeedback(MakeTopicFeedback("topic_1"));

  int pref_changes = 0;
  PrefChangeRegistrar registrar;
  registrar.Init(profile_.GetPrefs());
  registrar.Add(prefs::kContextHubTopicsFishfoodFeedback,
                base::BindLambdaForTesting([&] { ++pref_changes; }));

  service_.DeleteTopicFeedback("topic_missing");
  EXPECT_EQ(0, pref_changes);
  EXPECT_EQ(1u, service_.GetTopicFeedbacks().size());

  service_.DeleteTopicFeedback("topic_1");
  EXPECT_EQ(1, pref_changes);
  EXPECT_TRUE(service_.GetTopicFeedbacks().empty());
}

TEST_F(ContextHubServiceTest, ClearTopicFeedbacks) {
  service_.SetTopicFeedback(MakeTopicFeedback("topic_1"));
  service_.SetTopicFeedback(MakeTopicFeedback("topic_2"));
  EXPECT_EQ(2u, service_.GetTopicFeedbacks().size());

  service_.ClearTopicFeedbacks();
  EXPECT_TRUE(service_.GetTopicFeedbacks().empty());
  EXPECT_TRUE(GetTopicFeedbackPref().empty());
}

// Parsing details are covered by TopicFeedbackConversionsTest; this checks
// that the service skips, rather than propagates, entries the converter
// rejects.
TEST_F(ContextHubServiceTest, GetTopicFeedbacks_SkipsMalformedEntries) {
  service_.SetTopicFeedback(MakeTopicFeedback("topic_ok"));
  {
    ScopedDictPrefUpdate update(profile_.GetPrefs(),
                                prefs::kContextHubTopicsFishfoodFeedback);
    // Not a dictionary.
    update->Set("topic_not_dict", "oops");
    // Missing the required snapshot.
    update->Set("topic_no_snapshot",
                base::DictValue().Set("defects", base::ListValue()));
  }

  auto feedbacks = service_.GetTopicFeedbacks();
  ASSERT_EQ(1u, feedbacks.size());
  EXPECT_EQ("topic_ok", feedbacks[0]->id);
}

TEST_F(ContextHubServiceTest, TopicFeedback_PersistsAcrossRestart) {
  base::test::ScopedFeatureList fishfood_enabled;
  fishfood_enabled.InitAndEnableFeatureWithParameters(
      browser::context_hub::mojom::kTopics, {{"fishfood_feedback", "true"}});

  auto expected = MakeTopicFeedback("topic_1");
  service_.SetTopicFeedback(expected.Clone());

  // Simulate a browser restart with the param still enabled: the rating is
  // read back from prefs by the new service.
  std::unique_ptr<ContextHubService> restarted = CreateFreshService();
  auto feedbacks = restarted->GetTopicFeedbacks();
  ASSERT_EQ(1u, feedbacks.size());
  EXPECT_TRUE(mojo::Equals(expected, feedbacks[0]));
}

TEST_F(ContextHubServiceTest, TopicFeedback_ClearedOnStartupWhenDisabled) {
  service_.SetTopicFeedback(MakeTopicFeedback("topic_1"));
  ASSERT_FALSE(GetTopicFeedbackPref().empty());

  // Simulate a browser restart after the fishfood param was turned off (the
  // fixture leaves it at its default of false).
  ASSERT_FALSE(features::kTopicsFishfoodFeedback.Get());
  std::unique_ptr<ContextHubService> restarted = CreateFreshService();

  EXPECT_TRUE(GetTopicFeedbackPref().empty());
  EXPECT_TRUE(restarted->GetTopicFeedbacks().empty());
}

TEST_F(ContextHubServiceTest, ExecuteMemoryBankChat_Success) {
  base::test::TestFuture<bool> save_tab_future1;
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, GURL("https://example.com/1"),
                      "Title 1", "Page text 1"),
      save_tab_future1.GetCallback());
  EXPECT_TRUE(save_tab_future1.Get());

  base::test::TestFuture<bool> save_tab_future2;
  service_.SaveMemoryBankEntry(MemoryBankEntry(MemoryBankType::kTextSelection,
                                               GURL("https://example.com/2"),
                                               "Title 2", "Some selected text"),
                               save_tab_future2.GetCallback());
  EXPECT_TRUE(save_tab_future2.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> entries_future;
  service_.GetAllEntries(entries_future.GetCallback());
  auto entries = entries_future.Take();
  ASSERT_EQ(entries.size(), 2u);

  std::vector<int64_t> ids = {entries[0].id, entries[1].id};

  service_.AddMemoryBankChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_USER, "previous prompt");
  service_.AddMemoryBankChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT,
      "previous answer",
      {{.title = entries[0].tab_title, .url = entries[0].url}});

  optimization_guide::proto::ContextHubRequest captured_request;
  // Include valid, duplicate, negative, and out-of-bounds indices.
  ExpectModelExecution(
      CreateChatResponse("This is the LLM summary.",
                         /*cited_entry_indices=*/{1, 0, 1, -1, 5}),
      &captured_request);

  base::test::TestFuture<std::optional<std::string>,
                         std::vector<MemoryBankChatCitation>>
      future;
  service_.ExecuteMemoryBankChat(ids, "summarize these",
                                 /*save_to_history=*/true,
                                 future.GetCallback());
  auto [response_text, citations] = future.Take();

  EXPECT_EQ(
      captured_request.request_type(),
      optimization_guide::proto::CONTEXT_HUB_REQUEST_TYPE_MEMORY_BANK_CHAT);
  EXPECT_EQ(captured_request.user_command(), "summarize these");
  ASSERT_EQ(captured_request.entry_items_size(), 2);
  EXPECT_TRUE(captured_request.entry_items(0).has_memory_bank_entry());
  EXPECT_TRUE(captured_request.entry_items(1).has_memory_bank_entry());
  ASSERT_EQ(captured_request.chat_history_size(), 2);
  EXPECT_EQ(captured_request.chat_history(0).role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_USER);
  EXPECT_EQ(captured_request.chat_history(0).message_content(),
            "previous prompt");
  EXPECT_EQ(captured_request.chat_history(1).role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  EXPECT_EQ(captured_request.chat_history(1).message_content(),
            "previous answer");

  ASSERT_TRUE(response_text.has_value());
  EXPECT_EQ(*response_text, "This is the LLM summary.");
  ASSERT_EQ(citations.size(), 2u);
  EXPECT_EQ(citations[0].title, entries[1].tab_title);
  EXPECT_EQ(citations[0].url, entries[1].url);
  EXPECT_EQ(citations[1].title, entries[0].tab_title);
  EXPECT_EQ(citations[1].url, entries[0].url);

  std::vector<MemoryBankChatHistoryTurn> history =
      service_.GetMemoryBankChatHistory();
  ASSERT_EQ(history.size(), 4u);
  EXPECT_EQ(history[0].turn.role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_USER);
  EXPECT_EQ(history[0].turn.message_content(), "previous prompt");
  EXPECT_TRUE(history[0].citations.empty());
  EXPECT_EQ(history[1].turn.role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  EXPECT_EQ(history[1].turn.message_content(), "previous answer");
  ASSERT_EQ(history[1].citations.size(), 1u);
  EXPECT_EQ(history[1].citations[0].title, entries[0].tab_title);
  EXPECT_EQ(history[1].citations[0].url, entries[0].url);
  EXPECT_EQ(history[2].turn.role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_USER);
  EXPECT_EQ(history[2].turn.message_content(), "summarize these");
  EXPECT_TRUE(history[2].citations.empty());
  EXPECT_EQ(history[3].turn.role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  EXPECT_EQ(history[3].turn.message_content(), "This is the LLM summary.");
  ASSERT_EQ(history[3].citations.size(), 2u);
  EXPECT_EQ(history[3].citations[0].title, entries[1].tab_title);
  EXPECT_EQ(history[3].citations[0].url, entries[1].url);
  EXPECT_EQ(history[3].citations[1].title, entries[0].tab_title);
  EXPECT_EQ(history[3].citations[1].url, entries[0].url);
}

TEST_F(ContextHubServiceTest, ExecuteMemoryBankChat_NoSaveToHistory) {
  base::test::TestFuture<bool> save_tab_future;
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, GURL("https://example.com/1"),
                      /*tab_title=*/"", "Page text 1"),
      save_tab_future.GetCallback());
  EXPECT_TRUE(save_tab_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> entries_future;
  service_.GetAllEntries(entries_future.GetCallback());
  auto entries = entries_future.Take();
  ASSERT_EQ(entries.size(), 1u);

  std::vector<int64_t> ids = {entries[0].id};

  optimization_guide::proto::ContextHubRequest captured_request;
  ExpectModelExecution(
      CreateChatResponse("This is the LLM summary without history.",
                         /*cited_entry_indices=*/{0}),
      &captured_request);

  base::test::TestFuture<std::optional<std::string>,
                         std::vector<MemoryBankChatCitation>>
      future;
  service_.ExecuteMemoryBankChat(ids, "summarize these",
                                 /*save_to_history=*/false,
                                 future.GetCallback());
  auto [response_text, citations] = future.Take();
  EXPECT_EQ(captured_request.chat_history_size(), 0);
  ASSERT_TRUE(response_text.has_value());
  EXPECT_EQ(*response_text, "This is the LLM summary without history.");
  ASSERT_EQ(citations.size(), 1u);
  EXPECT_EQ(citations[0].title, "https://example.com/1");
  EXPECT_EQ(citations[0].url, GURL("https://example.com/1"));
  EXPECT_TRUE(service_.GetMemoryBankChatHistory().empty());
}

TEST_F(ContextHubServiceTest, ExecuteMemoryBankChat_WithImageEntry) {
  auto mock_image_fetcher =
      std::make_unique<testing::StrictMock<image_fetcher::MockImageFetcher>>();
  image_fetcher::MockImageFetcher* raw_image_fetcher = mock_image_fetcher.get();
  service_.SetImageFetcherForTesting(std::move(mock_image_fetcher));

  base::test::TestFuture<bool> save_tab_future;
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, GURL("https://example.com/1"),
                      "Title 1", "Page text 1"),
      save_tab_future.GetCallback());
  EXPECT_TRUE(save_tab_future.Get());

  MemoryBankEntry image_entry(
      MemoryBankType::kImage, GURL("https://example.com/1"), "Diagram Page",
      /*selected_text=*/std::nullopt, GURL("https://example.com/chart.png"));
  base::test::TestFuture<bool> save_image_future;
  service_.SaveMemoryBankEntry(std::move(image_entry),
                               save_image_future.GetCallback());
  EXPECT_TRUE(save_image_future.Get());

  MemoryBankEntry second_image_entry(
      MemoryBankType::kImage, GURL("https://example.com/1"), "Diagram Page",
      /*selected_text=*/std::nullopt, GURL("https://example.com/chart2.png"));
  base::test::TestFuture<bool> save_second_image_future;
  service_.SaveMemoryBankEntry(std::move(second_image_entry),
                               save_second_image_future.GetCallback());
  EXPECT_TRUE(save_second_image_future.Get());

  MemoryBankEntry duplicate_url_image_entry(
      MemoryBankType::kImage, GURL("https://example.com/1"), "Diagram Page",
      /*selected_text=*/std::nullopt, GURL("https://example.com/chart.png"));
  base::test::TestFuture<bool> save_duplicate_url_image_future;
  service_.SaveMemoryBankEntry(std::move(duplicate_url_image_entry),
                               save_duplicate_url_image_future.GetCallback());
  EXPECT_TRUE(save_duplicate_url_image_future.Get());

  MemoryBankEntry data_image_entry(
      MemoryBankType::kImage, GURL("https://example.com/data-page"),
      "Data Image Page", /*selected_text=*/std::nullopt,
      GURL("data:image/png;base64,iVBORw0KGgo="));
  base::test::TestFuture<bool> save_data_image_future;
  service_.SaveMemoryBankEntry(std::move(data_image_entry),
                               save_data_image_future.GetCallback());
  EXPECT_TRUE(save_data_image_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> entries_future;
  service_.GetAllEntries(entries_future.GetCallback());
  std::vector<MemoryBankEntry> entries = entries_future.Take();
  ASSERT_EQ(entries.size(), 5u);

  std::vector<int64_t> ids = {entries[0].id, entries[1].id, entries[2].id,
                              entries[3].id, entries[4].id};

  gfx::Image test_image = CreateTestImage(2, 2, SK_ColorBLUE);
  scoped_refptr<base::RefCountedMemory> expected_png =
      test_image.As1xPNGBytes();
  ASSERT_TRUE(expected_png);
  ASSERT_GT(expected_png->size(), 0u);

  EXPECT_CALL(
      *raw_image_fetcher,
      FetchImageAndData_(GURL("https://example.com/chart.png"), _, _, _))
      .WillOnce(
          [&test_image](const GURL&, image_fetcher::ImageDataFetcherCallback*,
                        image_fetcher::ImageFetcherCallback* image_callback,
                        image_fetcher::ImageFetcherParams) {
            std::move(*image_callback)
                .Run(test_image, image_fetcher::RequestMetadata());
          });
  EXPECT_CALL(
      *raw_image_fetcher,
      FetchImageAndData_(GURL("https://example.com/chart2.png"), _, _, _))
      .WillOnce(
          [&test_image](const GURL&, image_fetcher::ImageDataFetcherCallback*,
                        image_fetcher::ImageFetcherCallback* image_callback,
                        image_fetcher::ImageFetcherParams) {
            std::move(*image_callback)
                .Run(test_image, image_fetcher::RequestMetadata());
          });

  optimization_guide::proto::ContextHubRequest captured_request;
  ExpectModelExecution(
      CreateChatResponse("The diagram shows blue pixels.",
                         /*cited_entry_indices=*/{0, 1, 1, 2, 3, 4}),
      &captured_request);

  base::test::TestFuture<std::optional<std::string>,
                         std::vector<MemoryBankChatCitation>>
      future;
  service_.ExecuteMemoryBankChat(ids, "explain the diagram",
                                 /*save_to_history=*/true,
                                 future.GetCallback());
  auto [response_text, citations] = future.Take();

  ASSERT_EQ(captured_request.entry_items_size(), 5);
  size_t fetched_image_entry_count = 0;
  size_t unfetched_image_entry_count = 0;
  size_t tab_entry_count = 0;
  for (const optimization_guide::proto::EntryItem& item :
       captured_request.entry_items()) {
    ASSERT_TRUE(item.has_memory_bank_entry());
    const optimization_guide::proto::MemoryBankEntry& mb_entry =
        item.memory_bank_entry();
    if (mb_entry.type() == optimization_guide::proto::MEMORY_BANK_TYPE_IMAGE) {
      if (mb_entry.has_image_bytes()) {
        ++fetched_image_entry_count;
        EXPECT_EQ(mb_entry.image_bytes(), base::as_string_view(*expected_png));
      } else {
        ++unfetched_image_entry_count;
      }
    } else if (mb_entry.type() ==
               optimization_guide::proto::MEMORY_BANK_TYPE_TAB) {
      ++tab_entry_count;
      EXPECT_FALSE(mb_entry.has_image_bytes());
    }
  }
  EXPECT_EQ(fetched_image_entry_count, 3u);
  EXPECT_EQ(unfetched_image_entry_count, 1u);
  EXPECT_EQ(tab_entry_count, 1u);

  ASSERT_TRUE(response_text.has_value());
  EXPECT_EQ(*response_text, "The diagram shows blue pixels.");
  ASSERT_EQ(citations.size(), 4u);
  size_t image_citation_count = 0;
  size_t page_only_citation_count = 0;
  for (const MemoryBankChatCitation& citation : citations) {
    if (citation.image_url.has_value()) {
      ++image_citation_count;
      EXPECT_EQ(citation.title, "Diagram Page");
      EXPECT_EQ(citation.url, GURL("https://example.com/1"));
      EXPECT_TRUE(
          *citation.image_url == GURL("https://example.com/chart.png") ||
          *citation.image_url == GURL("https://example.com/chart2.png"));
    } else {
      ++page_only_citation_count;
      EXPECT_FALSE(citation.image_url.has_value());
    }
  }
  EXPECT_EQ(image_citation_count, 2u);
  EXPECT_EQ(page_only_citation_count, 2u);

  std::vector<MemoryBankChatHistoryTurn> history =
      service_.GetMemoryBankChatHistory();
  ASSERT_EQ(history.size(), 2u);
  EXPECT_EQ(history[0].turn.role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_USER);
  EXPECT_EQ(history[0].turn.message_content(), "explain the diagram");
  EXPECT_EQ(history[1].turn.role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  EXPECT_EQ(history[1].turn.message_content(),
            "The diagram shows blue pixels.");
}

TEST_F(ContextHubServiceTest, ExecuteMemoryBankChat_LimitsAttachedImages) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kMemoryBanks, {{features::kMaxMemoryBankChatImages.name, "2"}});

  auto mock_image_fetcher =
      std::make_unique<testing::StrictMock<image_fetcher::MockImageFetcher>>();
  image_fetcher::MockImageFetcher* raw_image_fetcher = mock_image_fetcher.get();
  service_.SetImageFetcherForTesting(std::move(mock_image_fetcher));

  for (const char* image_url :
       {"https://example.com/1.png", "https://example.com/2.png",
        "https://example.com/3.png"}) {
    base::test::TestFuture<bool> save_image_future;
    service_.SaveMemoryBankEntry(
        MemoryBankEntry(MemoryBankType::kImage, GURL("https://example.com"),
                        "Image Page", /*selected_text=*/std::nullopt,
                        GURL(image_url)),
        save_image_future.GetCallback());
    EXPECT_TRUE(save_image_future.Get());
  }

  base::test::TestFuture<std::vector<MemoryBankEntry>> entries_future;
  service_.GetAllEntries(entries_future.GetCallback());
  std::vector<MemoryBankEntry> entries = entries_future.Take();
  ASSERT_EQ(entries.size(), 3u);

  std::vector<int64_t> ids = {entries[0].id, entries[1].id, entries[2].id};

  gfx::Image test_image = CreateTestImage(2, 2, SK_ColorBLUE);

  // Only the first two image entries are fetched. The strict mock fails the
  // test if the image of the third entry is fetched.
  for (size_t i = 0; i < 2; ++i) {
    EXPECT_CALL(*raw_image_fetcher,
                FetchImageAndData_(*entries[i].image_url, _, _, _))
        .WillOnce(
            [&test_image](const GURL&, image_fetcher::ImageDataFetcherCallback*,
                          image_fetcher::ImageFetcherCallback* image_callback,
                          image_fetcher::ImageFetcherParams) {
              std::move(*image_callback)
                  .Run(test_image, image_fetcher::RequestMetadata());
            });
  }

  optimization_guide::proto::ContextHubRequest captured_request;
  ExpectModelExecution(CreateChatResponse("Compared the images."),
                       &captured_request);

  base::test::TestFuture<std::optional<std::string>,
                         std::vector<MemoryBankChatCitation>>
      future;
  service_.ExecuteMemoryBankChat(ids, "compare the images",
                                 /*save_to_history=*/false,
                                 future.GetCallback());
  auto [response_text, citations] = future.Take();
  ASSERT_TRUE(response_text.has_value());
  EXPECT_EQ(*response_text, "Compared the images.");

  // The image entry beyond the limit is still sent, without image bytes.
  ASSERT_EQ(captured_request.entry_items_size(), 3);
  EXPECT_TRUE(
      captured_request.entry_items(0).memory_bank_entry().has_image_bytes());
  EXPECT_TRUE(
      captured_request.entry_items(1).memory_bank_entry().has_image_bytes());
  EXPECT_EQ(captured_request.entry_items(2).memory_bank_entry().type(),
            optimization_guide::proto::MEMORY_BANK_TYPE_IMAGE);
  EXPECT_FALSE(
      captured_request.entry_items(2).memory_bank_entry().has_image_bytes());
}

TEST_F(ContextHubServiceTest, ExecuteMemoryBankChat_DownscalesLargeImages) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kMemoryBanks,
      {{features::kMaxMemoryBankChatImageDimension.name, "4"}});

  auto mock_image_fetcher =
      std::make_unique<testing::StrictMock<image_fetcher::MockImageFetcher>>();
  image_fetcher::MockImageFetcher* raw_image_fetcher = mock_image_fetcher.get();
  service_.SetImageFetcherForTesting(std::move(mock_image_fetcher));

  const GURL large_page_url("https://example.com/large");
  const GURL tall_page_url("https://example.com/tall");
  const GURL small_page_url("https://example.com/small");
  const GURL large_image_url("https://example.com/large.png");
  const GURL tall_image_url("https://example.com/tall.png");
  const GURL small_image_url("https://example.com/small.png");
  for (const auto& [page_url, image_url] :
       {std::make_pair(large_page_url, large_image_url),
        std::make_pair(tall_page_url, tall_image_url),
        std::make_pair(small_page_url, small_image_url)}) {
    base::test::TestFuture<bool> save_image_future;
    service_.SaveMemoryBankEntry(
        MemoryBankEntry(MemoryBankType::kImage, page_url, "Image Page",
                        /*selected_text=*/std::nullopt, image_url),
        save_image_future.GetCallback());
    EXPECT_TRUE(save_image_future.Get());
  }

  base::test::TestFuture<std::vector<MemoryBankEntry>> entries_future;
  service_.GetAllEntries(entries_future.GetCallback());
  std::vector<MemoryBankEntry> entries = entries_future.Take();
  ASSERT_EQ(entries.size(), 3u);

  std::vector<int64_t> ids = {entries[0].id, entries[1].id, entries[2].id};

  gfx::Image large_image = CreateTestImage(8, 2, SK_ColorBLUE);
  gfx::Image tall_image = CreateTestImage(1, 16, SK_ColorGREEN);
  gfx::Image small_image = CreateTestImage(2, 2, SK_ColorRED);

  for (const auto& [image_url, image] :
       {std::make_pair(large_image_url, large_image),
        std::make_pair(tall_image_url, tall_image),
        std::make_pair(small_image_url, small_image)}) {
    EXPECT_CALL(*raw_image_fetcher, FetchImageAndData_(image_url, _, _, _))
        .WillOnce([image](const GURL&, image_fetcher::ImageDataFetcherCallback*,
                          image_fetcher::ImageFetcherCallback* image_callback,
                          image_fetcher::ImageFetcherParams) {
          std::move(*image_callback)
              .Run(image, image_fetcher::RequestMetadata());
        });
  }

  optimization_guide::proto::ContextHubRequest captured_request;
  ExpectModelExecution(CreateChatResponse("Described the images."),
                       &captured_request);

  base::test::TestFuture<std::optional<std::string>,
                         std::vector<MemoryBankChatCitation>>
      future;
  service_.ExecuteMemoryBankChat(ids, "describe the images",
                                 /*save_to_history=*/false,
                                 future.GetCallback());
  auto [response_text, citations] = future.Take();
  ASSERT_TRUE(response_text.has_value());
  EXPECT_EQ(*response_text, "Described the images.");

  ASSERT_EQ(captured_request.entry_items_size(), 3);
  base::flat_map<GURL, std::pair<int, int>> decoded_dimensions_by_url;
  for (const optimization_guide::proto::EntryItem& item :
       captured_request.entry_items()) {
    const optimization_guide::proto::MemoryBankEntry& mb_entry =
        item.memory_bank_entry();
    ASSERT_TRUE(mb_entry.has_image_bytes());
    SkBitmap decoded =
        gfx::PNGCodec::Decode(base::as_byte_span(mb_entry.image_bytes()));
    ASSERT_FALSE(decoded.isNull());
    decoded_dimensions_by_url.emplace(
        GURL(mb_entry.url()),
        std::make_pair(decoded.width(), decoded.height()));
  }
  EXPECT_THAT(
      decoded_dimensions_by_url,
      UnorderedElementsAre(
          // Downscaled to fit within 4x4, preserving the 4:1 aspect ratio.
          FieldsAre(large_page_url, FieldsAre(4, 1)),
          // Portrait image with an extreme aspect ratio is clamped to >= 1px.
          FieldsAre(tall_page_url, FieldsAre(1, 4)),
          // Images within the limit keep their original size.
          FieldsAre(small_page_url, FieldsAre(2, 2))));
}

TEST_F(ContextHubServiceTest,
       ExecuteMemoryBankChat_NonPositiveMaxDimensionDisablesDownscaling) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kMemoryBanks,
      {{features::kMaxMemoryBankChatImageDimension.name, "0"}});

  auto mock_image_fetcher =
      std::make_unique<testing::StrictMock<image_fetcher::MockImageFetcher>>();
  image_fetcher::MockImageFetcher* raw_image_fetcher = mock_image_fetcher.get();
  service_.SetImageFetcherForTesting(std::move(mock_image_fetcher));

  const GURL image_url("https://example.com/large.png");
  base::test::TestFuture<bool> save_image_future;
  service_.SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kImage, GURL("https://example.com/large"),
                      "Image Page", /*selected_text=*/std::nullopt, image_url),
      save_image_future.GetCallback());
  ASSERT_TRUE(save_image_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> entries_future;
  service_.GetAllEntries(entries_future.GetCallback());
  std::vector<MemoryBankEntry> entries = entries_future.Take();
  ASSERT_EQ(entries.size(), 1u);

  gfx::Image image = CreateTestImage(8, 2, SK_ColorBLUE);

  EXPECT_CALL(*raw_image_fetcher, FetchImageAndData_(image_url, _, _, _))
      .WillOnce([image](const GURL&, image_fetcher::ImageDataFetcherCallback*,
                        image_fetcher::ImageFetcherCallback* image_callback,
                        image_fetcher::ImageFetcherParams) {
        std::move(*image_callback).Run(image, image_fetcher::RequestMetadata());
      });

  optimization_guide::proto::ContextHubRequest captured_request;
  ExpectModelExecution(CreateChatResponse("Described the image."),
                       &captured_request);

  base::test::TestFuture<std::optional<std::string>,
                         std::vector<MemoryBankChatCitation>>
      future;
  std::vector<int64_t> ids = {entries[0].id};
  service_.ExecuteMemoryBankChat(ids, "describe the image",
                                 /*save_to_history=*/false,
                                 future.GetCallback());
  auto [response_text, citations] = future.Take();
  ASSERT_TRUE(response_text.has_value());

  ASSERT_EQ(captured_request.entry_items_size(), 1);
  const optimization_guide::proto::MemoryBankEntry& mb_entry =
      captured_request.entry_items(0).memory_bank_entry();
  ASSERT_TRUE(mb_entry.has_image_bytes());
  SkBitmap decoded =
      gfx::PNGCodec::Decode(base::as_byte_span(mb_entry.image_bytes()));
  ASSERT_FALSE(decoded.isNull());
  EXPECT_EQ(decoded.width(), 8);
  EXPECT_EQ(decoded.height(), 2);
}

TEST_F(ContextHubServiceTest,
       ExecuteMemoryBankChat_ImageFetchFailureFallsBackGracefully) {
  auto mock_image_fetcher =
      std::make_unique<testing::StrictMock<image_fetcher::MockImageFetcher>>();
  image_fetcher::MockImageFetcher* raw_image_fetcher = mock_image_fetcher.get();
  service_.SetImageFetcherForTesting(std::move(mock_image_fetcher));

  MemoryBankEntry image_entry(
      MemoryBankType::kImage, GURL("https://example.com/2"), "Diagram Page",
      /*selected_text=*/std::nullopt, GURL("https://example.com/missing.png"));
  base::test::TestFuture<bool> save_image_future;
  service_.SaveMemoryBankEntry(std::move(image_entry),
                               save_image_future.GetCallback());
  EXPECT_TRUE(save_image_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> entries_future;
  service_.GetAllEntries(entries_future.GetCallback());
  std::vector<MemoryBankEntry> entries = entries_future.Take();
  ASSERT_EQ(entries.size(), 1u);

  std::vector<int64_t> ids = {entries[0].id};

  EXPECT_CALL(
      *raw_image_fetcher,
      FetchImageAndData_(GURL("https://example.com/missing.png"), _, _, _))
      .WillOnce([](const GURL&, image_fetcher::ImageDataFetcherCallback*,
                   image_fetcher::ImageFetcherCallback* image_callback,
                   image_fetcher::ImageFetcherParams) {
        std::move(*image_callback)
            .Run(gfx::Image(), image_fetcher::RequestMetadata());
      });

  optimization_guide::proto::ContextHubRequest captured_request;
  ExpectModelExecution(CreateChatResponse("Fallback response using metadata."),
                       &captured_request);

  base::test::TestFuture<std::optional<std::string>,
                         std::vector<MemoryBankChatCitation>>
      future;
  service_.ExecuteMemoryBankChat(ids, "explain the diagram",
                                 /*save_to_history=*/false,
                                 future.GetCallback());
  auto [response_text, citations] = future.Take();
  ASSERT_TRUE(response_text.has_value());
  EXPECT_EQ(*response_text, "Fallback response using metadata.");
  EXPECT_TRUE(citations.empty());

  ASSERT_EQ(captured_request.entry_items_size(), 1);
  const optimization_guide::proto::MemoryBankEntry& mb_entry =
      captured_request.entry_items(0).memory_bank_entry();
  EXPECT_EQ(mb_entry.type(), optimization_guide::proto::MEMORY_BANK_TYPE_IMAGE);
  EXPECT_FALSE(mb_entry.has_image_bytes());
}

TEST_F(ContextHubServiceTest, ExecuteMemoryBankChat_Error) {
  ExpectEmptyModelExecutionResult();

  base::test::TestFuture<std::optional<std::string>,
                         std::vector<MemoryBankChatCitation>>
      future;
  std::vector<int64_t> ids = {100};
  service_.ExecuteMemoryBankChat(ids, "hello", /*save_to_history=*/true,
                                 future.GetCallback());
  auto [response_text, citations] = future.Take();
  EXPECT_FALSE(response_text.has_value());
  EXPECT_TRUE(citations.empty());
  EXPECT_TRUE(service_.GetMemoryBankChatHistory().empty());

  ExpectModelExecutionError(
      optimization_guide::OptimizationGuideModelExecutionError::
          ModelExecutionError::kRequestThrottled);

  base::test::TestFuture<std::optional<std::string>,
                         std::vector<MemoryBankChatCitation>>
      throttled_future;
  service_.ExecuteMemoryBankChat(ids, "hello", /*save_to_history=*/true,
                                 throttled_future.GetCallback());
  auto [throttled_text, throttled_citations] = throttled_future.Take();
  EXPECT_EQ(throttled_text,
            "Unable to generate response due to high server load. Please try "
            "again later.");
  EXPECT_TRUE(throttled_citations.empty());
  EXPECT_TRUE(service_.GetMemoryBankChatHistory().empty());
}

TEST_F(ContextHubServiceTest, AddAndGetMemoryBankChatHistory) {
  service_.AddMemoryBankChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_USER, "User query");
  task_environment_.FastForwardBy(base::Milliseconds(1));
  service_.AddMemoryBankChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT,
      "Assistant memory answer",
      {{.title = "Source 1", .url = GURL("https://example.com/source1")}});

  std::vector<MemoryBankChatHistoryTurn> history =
      service_.GetMemoryBankChatHistory();
  ASSERT_EQ(history.size(), 2u);
  EXPECT_EQ(history[0].turn.role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_USER);
  EXPECT_EQ(history[0].turn.message_content(), "User query");
  EXPECT_TRUE(history[0].citations.empty());
  EXPECT_EQ(history[1].turn.role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  EXPECT_EQ(history[1].turn.message_content(), "Assistant memory answer");
  ASSERT_EQ(history[1].citations.size(), 1u);
  EXPECT_EQ(history[1].citations[0].title, "Source 1");
  EXPECT_EQ(history[1].citations[0].url, GURL("https://example.com/source1"));
}

TEST_F(ContextHubServiceTest, MemoryBankChatHistory_Clear) {
  service_.AddMemoryBankChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_USER, "Query");
  EXPECT_EQ(service_.GetMemoryBankChatHistory().size(), 1u);

  service_.ClearMemoryBankChatHistory();
  EXPECT_TRUE(service_.GetMemoryBankChatHistory().empty());
}

TEST_F(ContextHubServiceTest, UpdateAutoTodo) {
  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  AutoTodoEntry entry;
  entry.id = "todo_1";
  entry.title = "Initial Title";
  entry.status = AutoTodoEntry::Status::kActive;

  EXPECT_CALL(
      observer,
      OnAutoTodosChanged(ElementsAre(AllOf(
          Field(&AutoTodoEntry::id, "todo_1"),
          Field(&AutoTodoEntry::title, "Initial Title"),
          Field(&AutoTodoEntry::status, AutoTodoEntry::Status::kActive)))));

  base::test::TestFuture<bool> add_future;
  service_.UpdateAutoTodo(entry, add_future.GetCallback());
  EXPECT_TRUE(add_future.Get());

  AutoTodoEntry updated_entry;
  updated_entry.id = "todo_1";
  updated_entry.title = "Updated Title";
  updated_entry.status = AutoTodoEntry::Status::kCompleted;

  EXPECT_CALL(
      observer,
      OnAutoTodosChanged(ElementsAre(AllOf(
          Field(&AutoTodoEntry::id, "todo_1"),
          Field(&AutoTodoEntry::title, "Updated Title"),
          Field(&AutoTodoEntry::status, AutoTodoEntry::Status::kCompleted)))));

  base::test::TestFuture<bool> update_future;
  service_.UpdateAutoTodo(updated_entry, update_future.GetCallback());
  EXPECT_TRUE(update_future.Get());

  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service_.GetAutoTodos(get_future.GetCallback());
  auto items = get_future.Get();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].id, "todo_1");
  EXPECT_EQ(items[0].title, "Updated Title");
  EXPECT_EQ(items[0].status, AutoTodoEntry::Status::kCompleted);
}

TEST_F(ContextHubServiceTest, DeleteAutoTodoByTabId) {
  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  AutoTodoEntry entry;
  entry.id = "tp_todo_1";
  entry.title = "Tab Todo";
  entry.status = AutoTodoEntry::Status::kActive;
  entry.data = ThirdPartyData{
      .tab_id = 123,
      .group_type = ThirdPartyData::GroupType::kNudgeToClose,
  };

  // Add the auto todo entry to cache.
  base::test::TestFuture<bool> add_future;
  service_.UpdateAutoTodo(entry, add_future.GetCallback());
  EXPECT_TRUE(add_future.Get());

  EXPECT_CALL(observer, OnAutoTodosChanged(IsEmpty()));

  // Delete the auto todo entry by tab id.
  base::test::TestFuture<bool> delete_future;
  service_.DeleteAutoTodoByTabId(123, delete_future.GetCallback());
  EXPECT_TRUE(delete_future.Get());

  // Verify that the auto todo entry is deleted.
  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service_.GetAutoTodos(get_future.GetCallback());
  EXPECT_TRUE(get_future.Get().empty());
}

TEST_F(ContextHubServiceTest, ClearFirstPartyAutoTodos) {
  AutoTodoEntry fp_entry;
  fp_entry.id = "fp_todo_1";
  fp_entry.title = "Workspace Todo";
  fp_entry.status = AutoTodoEntry::Status::kActive;
  fp_entry.data = FirstPartyData{};

  AutoTodoEntry tp_entry;
  tp_entry.id = "tp_todo_1";
  tp_entry.title = "Browser Todo";
  tp_entry.status = AutoTodoEntry::Status::kActive;
  tp_entry.data = ThirdPartyData{
      .tab_id = 123,
      .group_type = ThirdPartyData::GroupType::kNudgeToClose,
  };

  base::test::TestFuture<bool> add_future1, add_future2;
  service_.UpdateAutoTodo(fp_entry, add_future1.GetCallback());
  EXPECT_TRUE(add_future1.Get());
  service_.UpdateAutoTodo(tp_entry, add_future2.GetCallback());
  EXPECT_TRUE(add_future2.Get());

  base::test::TestFuture<bool> clear_future;
  service_.ClearFirstPartyAutoTodos(clear_future.GetCallback());
  EXPECT_TRUE(clear_future.Get());
  EXPECT_TRUE(service_.GetFirstPartyGenerationMetadata()
                  .last_generation_time.is_null());
  EXPECT_FALSE(service_.GetFirstPartyGenerationMetadata().has_error);

  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service_.GetAutoTodos(get_future.GetCallback());
  auto items = get_future.Get();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].id, "tp_todo_1");
}

TEST_F(ContextHubServiceTest, ClearThirdPartyAutoTodos) {
  AutoTodoEntry fp_entry;
  fp_entry.id = "fp_todo_1";
  fp_entry.title = "Workspace Todo";
  fp_entry.status = AutoTodoEntry::Status::kActive;
  fp_entry.data = FirstPartyData{};

  AutoTodoEntry tp_entry;
  tp_entry.id = "tp_todo_1";
  tp_entry.title = "Browser Todo";
  tp_entry.status = AutoTodoEntry::Status::kActive;
  tp_entry.data = ThirdPartyData{
      .tab_id = 123,
      .group_type = ThirdPartyData::GroupType::kNudgeToClose,
  };

  base::test::TestFuture<bool> add_future1, add_future2;
  service_.UpdateAutoTodo(fp_entry, add_future1.GetCallback());
  EXPECT_TRUE(add_future1.Get());
  service_.UpdateAutoTodo(tp_entry, add_future2.GetCallback());
  EXPECT_TRUE(add_future2.Get());

  base::test::TestFuture<bool> clear_future;
  service_.ClearThirdPartyAutoTodos(clear_future.GetCallback());
  EXPECT_TRUE(clear_future.Get());
  EXPECT_TRUE(service_.GetThirdPartyGenerationMetadata()
                  .last_generation_time.is_null());
  EXPECT_FALSE(service_.GetThirdPartyGenerationMetadata().has_error);

  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service_.GetAutoTodos(get_future.GetCallback());
  auto items = get_future.Get();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].id, "fp_todo_1");
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextHubServiceTest, OnTabStripModelChanged_DeletesTabTodoOnTabClose) {
  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  auto web_contents = CreateEligibleTab();
  SessionID session_id =
      sessions::SessionTabHelper::IdForTab(web_contents.get());

  AutoTodoEntry entry;
  entry.id = "tp_todo_1";
  entry.title = "Tab Todo";
  entry.status = AutoTodoEntry::Status::kActive;
  entry.data = ThirdPartyData{
      .tab_id = session_id.id(),
      .group_type = ThirdPartyData::GroupType::kNudgeToClose,
  };

  base::test::TestFuture<bool> add_future;
  service_.UpdateAutoTodo(entry, add_future.GetCallback());
  EXPECT_TRUE(add_future.Get());

  EXPECT_CALL(observer, OnAutoTodosChanged(IsEmpty()));

  // Simulate tab removal via TabStripModelChange::kRemoved with
  // TabRemovedReason::kDeleted. Set session_id to a different historical
  // restore entry ID to verify the actual tab WebContents ID is used.
  TabStripModelChange::Remove remove;
  TabStripModelChange::RemovedTab removed_tab(
      /*tab=*/nullptr, /*index=*/0, TabRemovedReason::kDeleted,
      tabs::TabInterface::DetachReason::kDelete,
      SessionID::FromSerializedValue(99999));
  removed_tab.contents = web_contents.get();
  remove.contents.push_back(std::move(removed_tab));
  TabStripModelChange change(std::move(remove));
  TabStripSelectionChange selection;

  service_.OnTabStripModelChanged(/*tab_strip_model=*/nullptr, change,
                                  selection);

  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service_.GetAutoTodos(get_future.GetCallback());
  EXPECT_TRUE(get_future.Get().empty());
}

TEST_F(ContextHubServiceTest,
       OnTabStripModelChanged_DeletesTabTodoUsingWebContents) {
  MockServiceObserver observer;
  base::ScopedObservation<ContextHubService, ContextHubService::Observer>
      observation(&observer);
  observation.Observe(&service_);

  auto web_contents = CreateEligibleTab();
  SessionID session_id =
      sessions::SessionTabHelper::IdForTab(web_contents.get());

  AutoTodoEntry entry;
  entry.id = "tp_todo_1";
  entry.title = "Tab Todo";
  entry.status = AutoTodoEntry::Status::kActive;
  entry.data = ThirdPartyData{
      .tab_id = session_id.id(),
      .group_type = ThirdPartyData::GroupType::kNudgeToClose,
  };

  base::test::TestFuture<bool> add_future;
  service_.UpdateAutoTodo(entry, add_future.GetCallback());
  EXPECT_TRUE(add_future.Get());

  EXPECT_CALL(observer, OnAutoTodosChanged(IsEmpty()));

  // Simulate tab removal with web_contents and no session_id provided directly.
  TabStripModelChange::Remove remove;
  TabStripModelChange::RemovedTab removed_tab(
      /*tab=*/nullptr, /*index=*/0, TabRemovedReason::kDeleted,
      tabs::TabInterface::DetachReason::kDelete, std::nullopt);
  removed_tab.contents = web_contents.get();
  remove.contents.push_back(std::move(removed_tab));
  TabStripModelChange change(std::move(remove));
  TabStripSelectionChange selection;

  service_.OnTabStripModelChanged(/*tab_strip_model=*/nullptr, change,
                                  selection);

  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service_.GetAutoTodos(get_future.GetCallback());
  EXPECT_TRUE(get_future.Get().empty());
}

TEST_F(ContextHubServiceTest,
       OnTabStripModelChanged_IgnoresTabMovedToAnotherWindow) {
  AutoTodoEntry entry;
  entry.id = "tp_todo_1";
  entry.title = "Tab Todo";
  entry.status = AutoTodoEntry::Status::kActive;
  entry.data = ThirdPartyData{
      .tab_id = 123,
      .group_type = ThirdPartyData::GroupType::kNudgeToClose,
  };

  base::test::TestFuture<bool> add_future;
  service_.UpdateAutoTodo(entry, add_future.GetCallback());
  EXPECT_TRUE(add_future.Get());

  // Simulate tab moved to another tab strip (kInsertedIntoOtherTabStrip).
  TabStripModelChange::Remove remove;
  TabStripModelChange::RemovedTab removed_tab(
      /*tab=*/nullptr, /*index=*/0,
      TabRemovedReason::kInsertedIntoOtherTabStrip,
      tabs::TabInterface::DetachReason::kInsertIntoOtherWindow,
      SessionID::FromSerializedValue(123));
  remove.contents.push_back(std::move(removed_tab));
  TabStripModelChange change(std::move(remove));
  TabStripSelectionChange selection;

  service_.OnTabStripModelChanged(/*tab_strip_model=*/nullptr, change,
                                  selection);

  // Verify that the todo was NOT deleted.
  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service_.GetAutoTodos(get_future.GetCallback());
  EXPECT_EQ(1u, get_future.Get().size());
}
#endif

TEST_F(ContextHubServiceTest, GetAutoTodos) {
  base::test::TestFuture<std::vector<AutoTodoEntry>> get_empty_future;
  service_.GetAutoTodos(get_empty_future.GetCallback());
  EXPECT_TRUE(get_empty_future.Get().empty());

  AutoTodoEntry entry1;
  entry1.id = "todo_1";
  entry1.title = "Todo 1";
  entry1.description = "Description 1";
  entry1.status = AutoTodoEntry::Status::kActive;
  entry1.importance_score = 0.8f;
  entry1.data = FirstPartyData{
      .source_references = {GmailReference{
          .url = GURL("https://mail.google.com/1"), .subject = "Subject 1"}},
      .actionable_url = GURL("https://example.com/1"),
  };

  AutoTodoEntry entry2;
  entry2.id = "todo_2";
  entry2.title = "Todo 2";
  entry2.description = "Description 2";
  entry2.status = AutoTodoEntry::Status::kCompleted;
  entry2.importance_score = 0.5f;

  base::test::TestFuture<bool> update_future1;
  service_.UpdateAutoTodo(entry1, update_future1.GetCallback());
  EXPECT_TRUE(update_future1.Get());

  base::test::TestFuture<bool> update_future2;
  service_.UpdateAutoTodo(entry2, update_future2.GetCallback());
  EXPECT_TRUE(update_future2.Get());

  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service_.GetAutoTodos(get_future.GetCallback());
  auto items = get_future.Get();
  ASSERT_EQ(items.size(), 2u);

  EXPECT_EQ(items[0].id, "todo_2");
  EXPECT_EQ(items[0].title, "Todo 2");
  EXPECT_EQ(items[0].description, "Description 2");
  EXPECT_EQ(items[0].status, AutoTodoEntry::Status::kCompleted);
  EXPECT_FLOAT_EQ(items[0].importance_score, 0.5f);

  EXPECT_EQ(items[1].id, "todo_1");
  EXPECT_EQ(items[1].title, "Todo 1");
  EXPECT_EQ(items[1].description, "Description 1");
  EXPECT_EQ(items[1].status, AutoTodoEntry::Status::kActive);
  EXPECT_FLOAT_EQ(items[1].importance_score, 0.8f);
  EXPECT_TRUE(items[1].is_first_party());
}

TEST_F(ContextHubServiceTest, ConfirmAllTabGroups_EmptyGroups) {
  base::test::TestFuture<bool, std::vector<base::Uuid>> future;
  service_.ConfirmAllTabGroups(future.GetCallback());
  auto [success, added_group_guids] = future.Take();
  EXPECT_TRUE(success);
  EXPECT_TRUE(added_group_guids.empty());
}

TEST_F(ContextHubServiceTest, GetConfirmedTabGroups) {
  // 1. Open group with an open tab (should be included).
  tab_groups::SavedTabGroup open_group(u"Open Group",
                                       tab_groups::TabGroupColorId::kBlue, {},
                                       /*position=*/std::nullopt);
  open_group.SetLocalGroupId(tab_groups::test::GenerateRandomTabGroupID());
  tab_groups::SavedTabGroupTab open_tab(
      GURL("https://example.com"), u"Example", open_group.saved_guid(),
      /*position=*/0, /*saved_tab_guid=*/std::nullopt, /*local_tab_id=*/1);
  open_group.AddTabLocally(open_tab);
  fake_tab_group_sync_service_.AddGroup(open_group);

  // 2. Closed group without local_group_id (should be excluded).
  tab_groups::SavedTabGroup closed_group(u"Closed Group",
                                         tab_groups::TabGroupColorId::kRed, {},
                                         /*position=*/std::nullopt);
  tab_groups::SavedTabGroupTab closed_tab(
      GURL("https://example2.com"), u"Example 2", closed_group.saved_guid(),
      /*position=*/0, /*saved_tab_guid=*/std::nullopt, /*local_tab_id=*/2);
  closed_group.AddTabLocally(closed_tab);
  fake_tab_group_sync_service_.AddGroup(closed_group);

  // 3. Group with local_group_id but no open tabs (should be excluded).
  tab_groups::SavedTabGroup no_open_tabs_group(
      u"Group Without Open Tabs", tab_groups::TabGroupColorId::kGreen, {},
      /*position=*/std::nullopt);
  no_open_tabs_group.SetLocalGroupId(
      tab_groups::test::GenerateRandomTabGroupID());
  tab_groups::SavedTabGroupTab unopened_tab(
      GURL("https://example3.com"), u"Example 3",
      no_open_tabs_group.saved_guid(), /*position=*/0);
  no_open_tabs_group.AddTabLocally(unopened_tab);
  fake_tab_group_sync_service_.AddGroup(no_open_tabs_group);

  std::vector<TabGroupEntry> groups = service_.GetConfirmedTabGroups();
  ASSERT_EQ(groups.size(), 1u);
  EXPECT_EQ(groups[0].id, open_group.saved_guid().AsLowercaseString());
  EXPECT_EQ(groups[0].label, "Open Group");
  ASSERT_EQ(groups[0].tabs.size(), 1u);
  EXPECT_EQ(groups[0].tabs[0].id, 1);
  EXPECT_EQ(groups[0].tabs[0].title, "Example");
  EXPECT_EQ(groups[0].tabs[0].url, GURL("https://example.com"));

  std::optional<TabGroupEntry> fetched_group =
      service_.GetConfirmedTabGroup(open_group.saved_guid());
  ASSERT_TRUE(fetched_group.has_value());
  EXPECT_EQ(fetched_group->id, open_group.saved_guid().AsLowercaseString());
  EXPECT_EQ(fetched_group->tabs.size(), 1u);
}

TEST_F(ContextHubServiceTest, ConfirmAllTabGroups_Success) {
  std::vector<TabData> input_tabs = {
      {1, "Tab 1", GURL("https://example1.com")},
      {2, "Tab 2", GURL("https://example2.com")}};

  ExpectModelExecution(CreateSingleGroupResponse("Unconfirmed Group", {1, 2}));

  base::test::TestFuture<std::vector<TabGroupEntry>, std::vector<TabData>,
                         std::string>
      group_future;
  service_.GroupTabs(
      std::move(input_tabs), "",
      group_future.GetCallback<std::vector<TabGroupEntry>, std::vector<TabData>,
                               std::string>());
  EXPECT_TRUE(group_future.Wait());

  base::test::TestFuture<bool, std::vector<base::Uuid>> confirm_future;
  service_.ConfirmAllTabGroups(confirm_future.GetCallback());
  auto [success, added_guids] = confirm_future.Take();

  EXPECT_TRUE(success);
  ASSERT_EQ(added_guids.size(), 1u);

  // Verify group is now in sync service
  auto confirmed_groups = fake_tab_group_sync_service_.GetAllGroups();
  ASSERT_EQ(confirmed_groups.size(), 1u);
  EXPECT_EQ(confirmed_groups[0].saved_guid(), added_guids[0]);

  // Verify store is cleared
  base::test::TestFuture<std::vector<TabGroupEntry>> stored_groups_future;
  service_.GetTabGroups(stored_groups_future.GetCallback());
  EXPECT_TRUE(stored_groups_future.Get().empty());
}

TEST_F(ContextHubServiceTest, TabGroupStore_Null) {
  ContextHubService service_null_store(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service_, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      /*tab_group_store=*/nullptr,
      /*context_hub_backend=*/nullptr,
      std::make_unique<InMemoryAutoTodosStore>(),
      /*model_broker_client=*/nullptr);

  base::test::TestFuture<std::vector<TabGroupEntry>> get_future;
  service_null_store.GetTabGroups(get_future.GetCallback());
  EXPECT_TRUE(get_future.Get().empty());

  base::test::TestFuture<void> delete_future;
  service_null_store.DeleteAllTabGroups(delete_future.GetCallback());
  EXPECT_TRUE(delete_future.Wait());

  base::test::TestFuture<bool, std::vector<base::Uuid>> confirm_future;
  service_null_store.ConfirmAllTabGroups(confirm_future.GetCallback());
  auto [success, added_guids] = confirm_future.Take();
  EXPECT_FALSE(success);
  EXPECT_TRUE(added_guids.empty());
}

TEST_F(ContextHubServiceTest, GetConfirmedTabGroup_NotFound) {
  EXPECT_FALSE(service_.GetConfirmedTabGroup(base::Uuid::GenerateRandomV4())
                   .has_value());
}

TEST_F(ContextHubServiceTest, GetLocalGroupIdForConfirmedGroup) {
  tab_groups::SavedTabGroup group(u"Test Group",
                                  tab_groups::TabGroupColorId::kBlue, {},
                                  /*position=*/std::nullopt);
  tab_groups::LocalTabGroupID local_id =
      tab_groups::test::GenerateRandomTabGroupID();
  group.SetLocalGroupId(local_id);
  fake_tab_group_sync_service_.AddGroup(group);

  auto result = service_.GetLocalGroupIdForConfirmedGroup(group.saved_guid());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value(), local_id);

  EXPECT_FALSE(
      service_.GetLocalGroupIdForConfirmedGroup(base::Uuid::GenerateRandomV4())
          .has_value());
}

TEST_F(ContextHubServiceTest, RemoveConfirmedTabGroup) {
  tab_groups::SavedTabGroup group(u"Test Group",
                                  tab_groups::TabGroupColorId::kBlue, {},
                                  /*position=*/std::nullopt);
  fake_tab_group_sync_service_.AddGroup(group);

  EXPECT_TRUE(service_.RemoveConfirmedTabGroup(group.saved_guid()));
  EXPECT_TRUE(fake_tab_group_sync_service_.GetAllGroups().empty());

  EXPECT_FALSE(
      service_.RemoveConfirmedTabGroup(base::Uuid::GenerateRandomV4()));
}

TEST_F(ContextHubServiceTest, RemoveAllConfirmedTabGroups) {
  tab_groups::SavedTabGroup group1(u"Group 1",
                                   tab_groups::TabGroupColorId::kBlue, {},
                                   /*position=*/std::nullopt);
  tab_groups::SavedTabGroup group2(u"Group 2",
                                   tab_groups::TabGroupColorId::kRed, {},
                                   /*position=*/std::nullopt);
  fake_tab_group_sync_service_.AddGroup(group1);
  fake_tab_group_sync_service_.AddGroup(group2);
  ASSERT_EQ(fake_tab_group_sync_service_.GetAllGroups().size(), 2u);

  EXPECT_TRUE(service_.RemoveAllConfirmedTabGroups());
  EXPECT_TRUE(fake_tab_group_sync_service_.GetAllGroups().empty());
}

TEST_F(ContextHubServiceTest, ConnectLocalTabGroup) {
  tab_groups::SavedTabGroup group(u"Test Group",
                                  tab_groups::TabGroupColorId::kBlue, {},
                                  /*position=*/std::nullopt);
  fake_tab_group_sync_service_.AddGroup(group);

  tab_groups::LocalTabGroupID local_id =
      tab_groups::test::GenerateRandomTabGroupID();
  service_.ConnectLocalTabGroup(group.saved_guid(), local_id);

  auto updated_group = service_.GetConfirmedTabGroup(group.saved_guid());
  ASSERT_TRUE(updated_group.has_value());
  EXPECT_EQ(service_.GetLocalGroupIdForConfirmedGroup(group.saved_guid()),
            local_id);
}

TEST_F(ContextHubServiceTest, AutoTodos_TriggersOnStartupWhenTokensLoaded) {
  identity_test_environment_.MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);

  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _));

  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      std::make_unique<InMemoryTabGroupStore>(),
      /*context_hub_backend=*/nullptr,
      std::make_unique<InMemoryAutoTodosStore>(),
      /*model_broker_client=*/nullptr);
}

TEST_F(ContextHubServiceTest,
       AutoTodos_DoesNotTriggerOnStartupWhenNotSignedIn) {
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .Times(0);

  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      std::make_unique<InMemoryTabGroupStore>(),
      /*context_hub_backend=*/nullptr,
      std::make_unique<InMemoryAutoTodosStore>(),
      /*model_broker_client=*/nullptr);
}

TEST_F(ContextHubServiceTest, AutoTodos_TriggersWhenPrimaryAccountSignedIn) {
  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .Times(0);

  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      std::make_unique<InMemoryTabGroupStore>(),
      /*context_hub_backend=*/nullptr,
      std::make_unique<InMemoryAutoTodosStore>(),
      /*model_broker_client=*/nullptr);

  // When the user signs in, generation is triggered.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _));
  identity_test_environment_.MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);
}

TEST_F(ContextHubServiceTest, AutoTodos_TriggersWhenRefreshTokensLoaded) {
  AccountInfo account_info =
      identity_test_environment_.MakeAccountAvailable("test@example.com");
  identity_test_environment_.SetPrimaryAccount(account_info.GetEmail(),
                                               signin::ConsentLevel::kSignin);
  identity_test_environment_.ResetToAccountsNotYetLoadedFromDiskState();

  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .Times(0);

  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      std::make_unique<InMemoryTabGroupStore>(),
      /*context_hub_backend=*/nullptr,
      std::make_unique<InMemoryAutoTodosStore>(),
      /*model_broker_client=*/nullptr);

  // When refresh tokens finish loading from disk, generation is triggered.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _));
  identity_test_environment_.ReloadAccountsFromDisk();
}

TEST_F(ContextHubServiceTest, AutoTodos_DoesNotRunWhenFeatureDisabled) {
  identity_test_environment_.MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);

  personal_context::MockPersonalContextService mock_personal_context_service;
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .Times(0);

  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      std::make_unique<InMemoryTabGroupStore>(),
      /*context_hub_backend=*/nullptr,
      /*auto_todos_store=*/nullptr,
      /*model_broker_client=*/nullptr);
}

TEST_F(ContextHubServiceTest,
       AutoTodos_PeriodicTimer_TriggersAfterIntervalElapsed) {
  identity_test_environment_.MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);

  personal_context::proto::AutoTodosResponse expected_response;
  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  personal_context::MockPersonalContextService mock_personal_context_service;
  // Triggers once on startup and completes.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::ok(any_response))));

  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      std::make_unique<InMemoryTabGroupStore>(),
      /*context_hub_backend=*/nullptr,
      std::make_unique<InMemoryAutoTodosStore>(),
      /*model_broker_client=*/nullptr);

  // 12 hours later: should not trigger yet.
  task_environment_.FastForwardBy(base::Hours(12));

  // Next 12 hours (total 24h interval): should trigger again.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _));

  task_environment_.FastForwardBy(base::Hours(12));
}

TEST_F(ContextHubServiceTest, AutoTodos_ManualGenerationResetsPeriodicTimer) {
  identity_test_environment_.MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);

  personal_context::proto::AutoTodosResponse expected_response;
  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  personal_context::MockPersonalContextService mock_personal_context_service;
  // Triggers once on startup and completes.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::ok(any_response))));

  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      std::make_unique<InMemoryTabGroupStore>(),
      /*context_hub_backend=*/nullptr,
      std::make_unique<InMemoryAutoTodosStore>(),
      /*model_broker_client=*/nullptr);

  // Advance to 2 hours before the 24-hour periodic timer would trigger (22
  // hours after startup).
  task_environment_.FastForwardBy(base::Hours(22));

  // Trigger manual generation.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::ok(any_response))));

  base::test::TestFuture<bool> future;
  service.GenerateFirstPartyAutoTodos(future.GetCallback());
  EXPECT_TRUE(future.Get());

  // Fast-forward 2 hours (24 hours after startup). Because manual generation
  // reset the periodic timer, the timer should NOT trigger here.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .Times(0);
  task_environment_.FastForwardBy(base::Hours(2));

  // Fast-forward another 22 hours (24 hours after manual generation). The
  // periodic timer should now trigger.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _));

  task_environment_.FastForwardBy(base::Hours(22));
}

TEST_F(ContextHubServiceTest,
       AutoTodos_PowerResume_TriggersWhenIntervalElapsed) {
  base::test::ScopedPowerMonitorTestSource power_monitor_source;
  identity_test_environment_.MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);

  personal_context::proto::AutoTodosResponse expected_response;
  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  personal_context::MockPersonalContextService mock_personal_context_service;
  // Triggers once on startup and completes.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::ok(any_response))));

  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      std::make_unique<InMemoryTabGroupStore>(),
      /*context_hub_backend=*/nullptr,
      std::make_unique<InMemoryAutoTodosStore>(),
      /*model_broker_client=*/nullptr);

  // 10 hours of uptime.
  task_environment_.FastForwardBy(base::Hours(10));

  // Machine suspends.
  power_monitor_source.GenerateSuspendEvent();

  // 15 hours pass while suspended (total 25 hours wall-clock time since last
  // generation).
  task_environment_.AdvanceClock(base::Hours(15));

  // Machine resumes. Since >= 24 hours have elapsed, generation should trigger.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::ok(any_response))));

  power_monitor_source.GenerateResumeEvent();
}

TEST_F(ContextHubServiceTest,
       AutoTodos_PowerResume_AdjustsTimerWhenIntervalNotElapsed) {
  base::test::ScopedPowerMonitorTestSource power_monitor_source;

  identity_test_environment_.MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);

  personal_context::proto::AutoTodosResponse expected_response;
  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  personal_context::MockPersonalContextService mock_personal_context_service;
  // Triggers once on startup and completes.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::ok(any_response))));

  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      std::make_unique<InMemoryTabGroupStore>(),
      /*context_hub_backend=*/nullptr,
      std::make_unique<InMemoryAutoTodosStore>(),
      /*model_broker_client=*/nullptr);

  // 6 hours of uptime.
  task_environment_.FastForwardBy(base::Hours(6));

  // Machine suspends and sleeps for 10 hours.
  power_monitor_source.GenerateSuspendEvent();
  task_environment_.AdvanceClock(base::Hours(10));

  // Machine resumes. 16 hours elapsed in total (< 24 hours).
  // It should NOT trigger generation immediately, but adjust the timer to fire
  // in 8 hours (24 - 16).
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .Times(0);

  power_monitor_source.GenerateResumeEvent();

  // Fast forward 7 hours (23 hours total wall-clock time). Still shouldn't
  // trigger.
  task_environment_.FastForwardBy(base::Hours(7));

  // Fast forward 1 more hour (24 hours total wall-clock time). Timer fires.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::ok(any_response))));

  task_environment_.FastForwardBy(base::Hours(1));

  // Verify that after successful generation, the timer is restored to the full
  // 24-hour interval rather than repeating the shortened 8-hour delay.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .Times(0);
  task_environment_.FastForwardBy(base::Hours(8));

  // At +24 hours after generation (8h + 16h), the timer fires again.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _));
  task_environment_.FastForwardBy(base::Hours(16));
}

TEST_F(ContextHubServiceTest,
       AutoTodos_DoesNotTriggerRepeatedlyInSameSessionWhenRecent) {
  identity_test_environment_.MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);

  personal_context::proto::AutoTodosResponse expected_response;
  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  personal_context::MockPersonalContextService mock_personal_context_service;
  // Triggers once on startup and finishes.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::ok(any_response))));

  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      std::make_unique<InMemoryTabGroupStore>(),
      /*context_hub_backend=*/nullptr,
      std::make_unique<InMemoryAutoTodosStore>(),
      /*model_broker_client=*/nullptr);

  // Advance time by only 10 minutes.
  task_environment_.FastForwardBy(base::Minutes(10));

  // Simulating token reloads or auth error updates within the same session
  // should not trigger redundant generation.
  EXPECT_CALL(
      mock_personal_context_service,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .Times(0);

  identity_test_environment_.ReloadAccountsFromDisk();
}

TEST_F(ContextHubServiceTest, PendingMemoryBankEntryLifecycle) {
  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service_, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      std::make_unique<InMemoryTabGroupStore>(),
      /*context_hub_backend=*/nullptr,
      std::make_unique<InMemoryAutoTodosStore>(),
      /*model_broker_client=*/nullptr);

  // When no pending entry is set, GetPendingMemoryBankEntry returns nullopt.
  EXPECT_FALSE(service.GetPendingMemoryBankEntry().has_value());

  MemoryBankEntry pending(MemoryBankType::kTextSelection,
                          GURL("https://example.com/pending"), "Pending Title",
                          "Pending selected text");

  service.SetPendingMemoryBankEntry(std::move(pending));

  auto fetched = service.GetPendingMemoryBankEntry();
  ASSERT_TRUE(fetched.has_value());
  EXPECT_EQ(fetched->type, MemoryBankType::kTextSelection);
  EXPECT_EQ(fetched->url, GURL("https://example.com/pending"));
  EXPECT_EQ(fetched->tab_title, "Pending Title");
  EXPECT_EQ(fetched->selected_text, "Pending selected text");

  // Save pending entry with tags, note, and collection.
  bool saved = service.SavePendingMemoryBankEntry(
      {"tag1", "tag2"}, "Pending Note", "Pending Collection");
  EXPECT_TRUE(saved);

  // After saving, the pending entry should no longer exist.
  EXPECT_FALSE(service.GetPendingMemoryBankEntry().has_value());

  // Verify the entry was committed to the memory bank.
  base::test::TestFuture<std::vector<MemoryBankEntry>> entries_future;
  service.GetAllEntries(entries_future.GetCallback());
  auto entries = entries_future.Take();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].url, GURL("https://example.com/pending"));
  EXPECT_EQ(entries[0].tab_title, "Pending Title");
  EXPECT_EQ(entries[0].selected_text, "Pending selected text");
  EXPECT_THAT(entries[0].tags, UnorderedElementsAre("tag1", "tag2"));
  EXPECT_EQ(entries[0].note, "Pending Note");
  EXPECT_EQ(entries[0].collection, "Pending Collection");
}

TEST_F(ContextHubServiceTest,
       PendingMemoryBankEntryLifecycleDefaultParameters) {
  ContextHubService service(
      &profile_, identity_test_environment_.identity_manager(),
      &mock_personal_context_service_, &mock_remote_model_executor_,
      &fake_tab_group_sync_service_, &mock_page_content_extraction_service_,
      /*embedder=*/nullptr, /*embedder_metadata_provider=*/nullptr,
      std::make_unique<InMemoryMemoryBank>(),
      std::make_unique<InMemoryTabGroupStore>(),
      /*context_hub_backend=*/nullptr,
      std::make_unique<InMemoryAutoTodosStore>(),
      /*model_broker_client=*/nullptr);

  MemoryBankEntry pending(MemoryBankType::kTextSelection,
                          GURL("https://example.com/pending"), "Pending Title",
                          "Pending selected text");
  service.SetPendingMemoryBankEntry(std::move(pending));

  // Save pending entry using default parameters (no tags, note, or collection).
  bool saved = service.SavePendingMemoryBankEntry();
  EXPECT_TRUE(saved);
  EXPECT_FALSE(service.GetPendingMemoryBankEntry().has_value());

  base::test::TestFuture<std::vector<MemoryBankEntry>> entries_future;
  service.GetAllEntries(entries_future.GetCallback());
  auto entries = entries_future.Take();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].url, GURL("https://example.com/pending"));
  EXPECT_TRUE(entries[0].tags.empty());
  EXPECT_FALSE(entries[0].note.has_value());
  EXPECT_FALSE(entries[0].collection.has_value());
}

TEST_F(ContextHubServiceTest,
       ExecuteSmartSearch_PopulatesNaturalLanguageQueryAndSanitizesResults) {
  personal_context::proto::SmartSearchResponse expected_response;
  auto* item = expected_response.mutable_natural_language_query()->add_items();
  item->set_description("Quarterly roadmap discussion.");

  auto* drive_ref = item->add_source_references();
  drive_ref->mutable_drive()->set_name("Q4 Roadmap");
  drive_ref->mutable_drive()->set_url("https://docs.google.com/document/d/1");

  auto* gmail_ref = item->add_source_references();
  gmail_ref->mutable_gmail()->set_subject("Roadmap review");

  auto* photos_ref = item->add_source_references();
  photos_ref->mutable_photos()->set_photos_url(
      "https://photos.google.com/photo/1");

  auto* history_ref = item->add_source_references();
  history_ref->mutable_chrome_history_entry()->set_url("https://example.com");

  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_SMART_SEARCH,
                   _, _, _))
      .WillOnce(
          [&](personal_context::proto::ContextMemoryFeature feature,
              const google::protobuf::MessageLite& request_metadata,
              const personal_context::ContextMemoryRequestOptions& options,
              personal_context::FetchContextCallback callback) {
            ASSERT_EQ(
                request_metadata.GetTypeName(),
                personal_context::proto::SmartSearchRequest::default_instance()
                    .GetTypeName());
            const auto& request =
                static_cast<const personal_context::proto::SmartSearchRequest&>(
                    request_metadata);
            EXPECT_TRUE(request.has_natural_language_query());
            EXPECT_EQ(request.natural_language_query().input_query(),
                      "quarterly roadmap");
            EXPECT_EQ(options.request_timeout,
                      features::kSmartSearchTimeout.Get());
            std::move(callback).Run(personal_context::FetchContextResult(
                base::ok(std::move(any_response))));
          });

  base::test::TestFuture<
      const std::vector<personal_context::proto::SmartSearchItem>&>
      future;
  service_.ExecuteSmartSearch("quarterly roadmap", future.GetCallback());

  const auto& results = future.Get();
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results[0].description(), "Quarterly roadmap discussion.");
  ASSERT_EQ(results[0].source_references_size(), 3);
  EXPECT_TRUE(results[0].source_references(0).has_drive());
  EXPECT_EQ(results[0].source_references(0).drive().name(), "Q4 Roadmap");
  EXPECT_EQ(results[0].source_references(0).drive().url(),
            "https://docs.google.com/document/d/1");
  EXPECT_TRUE(results[0].source_references(1).has_gmail());
  EXPECT_EQ(results[0].source_references(1).gmail().subject(),
            "Roadmap review");
  EXPECT_TRUE(results[0].source_references(2).has_photos());
  EXPECT_EQ(results[0].source_references(2).photos().photos_url(),
            "https://photos.google.com/photo/1");
}

TEST_F(ContextHubServiceTest,
       ExecuteSmartSearch_ReturnsEmptyWhenNaturalLanguageQueryUnset) {
  personal_context::proto::SmartSearchResponse expected_response;
  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_SMART_SEARCH,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  base::test::TestFuture<
      const std::vector<personal_context::proto::SmartSearchItem>&>
      future;
  service_.ExecuteSmartSearch("roadmap", future.GetCallback());

  EXPECT_TRUE(future.Get().empty());
}

TEST_F(ContextHubServiceTest, ExecuteSmartSearch_ReturnsEmptyOnFetchFailure) {
  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_SMART_SEARCH,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::unexpected(
              personal_context::ContextMemoryError::FromExecutionError(
                  personal_context::ContextMemoryError::ExecutionError::
                      kUnknown)))));

  base::test::TestFuture<
      const std::vector<personal_context::proto::SmartSearchItem>&>
      future;
  service_.ExecuteSmartSearch("roadmap", future.GetCallback());

  EXPECT_TRUE(future.Get().empty());
}

TEST_F(ContextHubServiceTest, ExecuteSmartSearch_ReturnsEmptyOnParseFailure) {
  personal_context::proto::Any any_response;
  any_response.set_value(
      "\x0a\x05"
      "abc");

  EXPECT_CALL(
      mock_personal_context_service_,
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_SMART_SEARCH,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  base::test::TestFuture<
      const std::vector<personal_context::proto::SmartSearchItem>&>
      future;
  service_.ExecuteSmartSearch("roadmap", future.GetCallback());

  EXPECT_TRUE(future.Get().empty());
}

// `ProjectResumeFetcher` has its own tests. These cover how
// `ContextHubService` uses it.
class ContextHubServiceProjectResumeTest : public ContextHubServiceTest {
 protected:
  ContextHubServiceProjectResumeTest() {
    // Signing in also starts Auto Todos generation, which these tests ignore.
    EXPECT_CALL(
        mock_personal_context_service_,
        FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                     _, _, _))
        .Times(AnyNumber());
    // Each Project Resume request counts towards `request_count_` and waits in
    // `pending_requests_` for a reply.
    EXPECT_CALL(
        mock_personal_context_service_,
        FetchContext(
            personal_context::proto::CONTEXT_MEMORY_FEATURE_PROJECT_RESUME, _,
            _, _))
        .WillRepeatedly(
            [this](personal_context::proto::ContextMemoryFeature,
                   const google::protobuf::MessageLite&,
                   const personal_context::ContextMemoryRequestOptions&,
                   personal_context::FetchContextCallback callback) {
              ++request_count_;
              pending_requests_.push_back(std::move(callback));
            });
  }

  // Fetches Project Resume from `service_with_store_` and replies to the
  // request that this starts, if any, with one card titled `title`. Returns
  // the titles of the fetched cards.
  std::vector<std::string> FetchCardTitles(const std::string& title) {
    base::test::TestFuture<ProjectResumeFetchResult> future;
    service_with_store_->FetchProjectResume(/*force_refresh=*/false,
                                            future.GetCallback());
    if (!pending_requests_.empty()) {
      personal_context::proto::ProjectResumeResponse response;
      response.add_cards()->set_title(title);
      personal_context::proto::Any any_response;
      response.SerializeToString(any_response.mutable_value());
      std::move(pending_requests_.back())
          .Run(personal_context::FetchContextResult(base::ok(any_response)));
      pending_requests_.pop_back();
    }
    std::vector<std::string> titles;
    for (const personal_context::proto::ProjectCard& card :
         future.Take().cards) {
      titles.emplace_back(card.title());
    }
    return titles;
  }

  std::unique_ptr<ContextHubService> service_with_store_ =
      std::make_unique<ContextHubService>(
          &profile_,
          identity_test_environment_.identity_manager(),
          &mock_personal_context_service_,
          &mock_remote_model_executor_,
          &fake_tab_group_sync_service_,
          &mock_page_content_extraction_service_,
          /*embedder=*/nullptr,
          /*embedder_metadata_provider=*/nullptr,
          std::make_unique<InMemoryMemoryBank>(),
          std::make_unique<InMemoryTabGroupStore>(),
          /*context_hub_backend=*/nullptr,
          std::make_unique<InMemoryAutoTodosStore>(),
          /*model_broker_client=*/nullptr,
          std::make_unique<InMemoryProjectResumeStore>());
  int request_count_ = 0;
  std::vector<personal_context::FetchContextCallback> pending_requests_;
};

TEST_F(ContextHubServiceProjectResumeTest, FetchesAndCachesCards) {
  EXPECT_THAT(FetchCardTitles("First"), ElementsAre("First"));
  EXPECT_THAT(FetchCardTitles("Unused"), ElementsAre("First"));
  EXPECT_EQ(request_count_, 1);
}

#if !BUILDFLAG(IS_CHROMEOS)  // Signing out does not work on ChromeOS.
TEST_F(ContextHubServiceProjectResumeTest, SignOutClearsCachedCards) {
  identity_test_environment_.MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);
  ASSERT_THAT(FetchCardTitles("First"), ElementsAre("First"));

  identity_test_environment_.ClearPrimaryAccount();

  EXPECT_THAT(FetchCardTitles("Signed out"), ElementsAre("Signed out"));
  EXPECT_EQ(request_count_, 2);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(ContextHubServiceProjectResumeTest, ShutdownAnswersWaitingCallers) {
  base::test::TestFuture<ProjectResumeFetchResult> in_flight;
  service_with_store_->FetchProjectResume(/*force_refresh=*/false,
                                          in_flight.GetCallback());
  ASSERT_EQ(request_count_, 1);

  service_with_store_.reset();

  ASSERT_TRUE(in_flight.IsReady());
  EXPECT_TRUE(in_flight.Take().has_error);
}

TEST_F(ContextHubServiceProjectResumeTest, ReturnsNothingWithoutStore) {
  // `service_` is created without a Project Resume store, as the factory does
  // when the feature is disabled.
  base::test::TestFuture<ProjectResumeFetchResult> future;
  service_.FetchProjectResume(/*force_refresh=*/false, future.GetCallback());

  ProjectResumeFetchResult result = future.Take();
  EXPECT_TRUE(result.cards.empty());
  EXPECT_FALSE(result.has_error);
  EXPECT_EQ(request_count_, 0);
}

}  // namespace
}  // namespace context_hub
