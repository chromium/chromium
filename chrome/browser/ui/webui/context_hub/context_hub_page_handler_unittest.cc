// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/context_hub/context_hub_page_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/base_paths.h"
#include "base/callback_list.h"
#include "base/check_deref.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "chrome/browser/context_hub/auto_todos/auto_todo_entry.h"
#include "chrome/browser/context_hub/auto_todos/in_memory_auto_todos_store.h"
#include "chrome/browser/context_hub/context_hub_service.h"
#include "chrome/browser/context_hub/context_hub_service_factory.h"
#include "chrome/browser/context_hub/features.h"
#include "chrome/browser/context_hub/memory_bank/database_memory_bank.h"
#include "chrome/browser/context_hub/memory_bank/memory_bank_chat_types.h"
#include "chrome/browser/context_hub/prefs.h"
#include "chrome/browser/context_hub/storage/context_hub_backend_impl.h"
#include "chrome/browser/context_hub/tab_group_store/in_memory_tab_group_store.h"
#include "chrome/browser/context_hub/topics/topics_feedback_exporter.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/launchpad/features.h"
#include "chrome/browser/launchpad/launchpad_service_factory.h"
#include "chrome/browser/launchpad/launchpad_task.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/page_content_annotations/page_content_extraction_service_factory.h"
#include "chrome/browser/personal_context/personal_context_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-features.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom.h"
#include "chrome/browser/ui/webui/context_hub/context_hub_ui.h"
#include "chrome/test/base/testing_profile.h"
#include "components/favicon/core/test/mock_favicon_service.h"
#include "components/favicon_base/favicon_types.h"
#include "components/history/core/browser/history_database_params.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/history/core/browser/journeys/journey.h"
#include "components/history/core/browser/journeys/journey_row.h"
#include "components/history/core/browser/url_row.h"
#include "components/history/core/test/test_history_database.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/core/model_execution/optimization_guide_model_execution_error.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/proto/features/context_hub.pb.h"
#include "components/passage_embeddings/core/passage_embeddings_test_util.h"
#include "components/personal_context/core/mock_personal_context_service.h"
#include "components/personal_context/core/personal_context_service.h"
#include "components/personal_context/proto/features/auto_todos.pb.h"
#include "components/personal_context/proto/features/common_data.pb.h"
#include "components/personal_context/proto/features/smart_search.pb.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/saved_tab_groups/public/types.h"
#include "components/saved_tab_groups/test_support/fake_tab_group_sync_service.h"
#include "components/saved_tab_groups/test_support/saved_tab_group_test_utils.h"
#include "components/sessions/content/session_tab_helper.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/test_support/fake_message_dispatch_context.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/url_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/context_hub/memory_banks_shortcut.h"
#include "chrome/browser/context_hub/record_replay/record_replay_side_panel_coordinator.h"  // nogncheck
#include "chrome/browser/context_hub/record_replay/record_replay_side_panel_coordinator_factory.h"  // nogncheck
#include "chrome/browser/context_hub/record_replay/recording_artifacts.h"  // nogncheck
#include "chrome/browser/context_hub/record_replay/skill_recording_service.h"  // nogncheck
#include "chrome/browser/context_hub/record_replay/skill_recording_service_factory.h"  // nogncheck
#include "chrome/browser/glic/glic_pref_names.h"                    // nogncheck
#include "chrome/browser/glic/glic_profile_manager.h"               // nogncheck
#include "chrome/browser/glic/host/context/glic_sharing_utils.h"    // nogncheck
#include "chrome/browser/glic/public/glic_enabling.h"               // nogncheck
#include "chrome/browser/glic/public/glic_invoke_options.h"         // nogncheck
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"  // nogncheck
#include "chrome/browser/glic/test_support/glic_test_util.h"        // nogncheck
#include "chrome/browser/glic/test_support/mock_glic_instance.h"    // nogncheck
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"  // nogncheck
#include "chrome/browser/ui/browser_manager_service.h"          // nogncheck
#include "chrome/browser/ui/browser_manager_service_factory.h"  // nogncheck
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"  // nogncheck
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"  // nogncheck
#include "chrome/browser/ui/side_panel/mock_side_panel_ui.h"       // nogncheck
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"      // nogncheck
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"     // nogncheck
#include "chrome/browser/ui/side_panel/side_panel_enums.h"         // nogncheck
#include "chrome/browser/ui/side_panel/side_panel_registry.h"      // nogncheck
#include "chrome/browser/ui/tabs/tab_strip_model.h"                // nogncheck
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"  // nogncheck
#include "chrome/browser/ui/webui/webui_embedding_context.h"       // nogncheck
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"  // nogncheck
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/optimization_guide/core/model_execution/remote_model_executor.h"
#include "components/optimization_guide/core/model_quality/model_quality_log_entry.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"  // nogncheck
#include "components/prefs/pref_service.h"              // nogncheck
#include "components/skills/features.h"                 // nogncheck
#include "components/skills/public/skills_prefs.h"      // nogncheck
#include "components/tabs/public/mock_tab_interface.h"  // nogncheck
#include "components/tabs/public/tab_interface.h"       // nogncheck
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/command.h"
#include "ui/base/clipboard/test/test_clipboard.h"  // nogncheck
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/speech/cros_speech_recognition_service_factory.h"  // nogncheck
#else
#include "chrome/browser/speech/speech_recognition_service_factory.h"  // nogncheck
#endif
#endif

namespace context_hub {
namespace {

using ::base::test::RunOnceCallback;
using ::testing::_;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::FieldsAre;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::VariantWith;

#if !BUILDFLAG(IS_ANDROID)
using ::testing::HasSubstr;
using ::testing::WithArg;

class MockTabProvider : public ContextHubPageHandler::TabProvider {
 public:
  MOCK_METHOD(std::vector<content::WebContents*>, GetTabs, (), (override));
  MOCK_METHOD(std::vector<content::WebContents*>,
              GetUngroupedTabs,
              (),
              (override));
  MOCK_METHOD(void, SwitchToTab, (int64_t), (override));
  MOCK_METHOD(void, CloseTab, (int64_t), (override));
  MOCK_METHOD(bool,
              ConfirmTabGroups,
              (base::span<const context_hub::TabGroupEntry>),
              (override));
  MOCK_METHOD(void,
              RemoveGroupFromTabstripIfOpen,
              (const base::Uuid&),
              (override));
  MOCK_METHOD(void,
              UngroupGroupFromTabstripIfOpen,
              (const base::Uuid&),
              (override));
  MOCK_METHOD(bool,
              OpenUrlsInTabGroup,
              (const std::string&, base::span<const GURL>),
              (override));
  MOCK_METHOD(void,
              OpenTopic,
              (browser::context_hub::mojom::TopicIdOrUrlPtr),
              (override));
};
#endif

class MockHistoryService : public history::HistoryService {
 public:
  MockHistoryService() = default;
  ~MockHistoryService() override = default;

  MOCK_METHOD(base::CancelableTaskTracker::TaskId,
              GetAllJourneys,
              (history::HistoryService::GetAllJourneysCallback callback,
               base::CancelableTaskTracker* tracker),
              (override));
  MOCK_METHOD(base::CancelableTaskTracker::TaskId,
              GetJourney,
              (const std::string& journey_id,
               history::HistoryService::GetJourneyCallback callback,
               base::CancelableTaskTracker* tracker),
              (override));
  MOCK_METHOD(
      base::CancelableTaskTracker::TaskId,
      GetUnresolvableJourneysCountForFishfood,
      (history::HistoryService::GetUnresolvableJourneysCountForFishfoodCallback
           callback,
       base::CancelableTaskTracker* tracker),
      (override));
  MOCK_METHOD(base::CancelableTaskTracker::TaskId,
              GetAnnotatedVisits,
              (const history::QueryOptions& options,
               bool compute_redirect_chain_start_properties,
               bool get_unclustered_visits_only,
               history::HistoryService::GetAnnotatedVisitsCallback callback,
               base::CancelableTaskTracker* tracker),
              (const, override));
};

std::unique_ptr<KeyedService> BuildMockHistoryService(
    content::BrowserContext* context) {
  auto service = std::make_unique<testing::NiceMock<MockHistoryService>>();
  service->Init(history::TestHistoryDatabaseParamsForPath(context->GetPath()));
  return service;
}

class MockPage : public browser::context_hub::mojom::Page {
 public:
  MockPage() = default;
  ~MockPage() override = default;

  mojo::PendingRemote<browser::context_hub::mojom::Page> BindAndGetRemote() {
    DCHECK(!receiver_.is_bound());
    return receiver_.BindNewPipeAndPassRemote();
  }

  void Flush() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void,
              OnAutoTodosChanged,
              (const std::vector<context_hub::AutoTodoEntry>&),
              (override));
  MOCK_METHOD(void,
              OnFirstPartyAutoTodosGenerationStateChanged,
              (bool),
              (override));
  MOCK_METHOD(void,
              OnTasksChanged,
              (const std::vector<launchpad::LaunchpadTask>&),
              (override));
  MOCK_METHOD(void,
              OnTasksGenerationStateChanged,
              (const launchpad::TasksGenerationMetadata&),
              (override));
  MOCK_METHOD(void,
              OnThirdPartyAutoTodosGenerationStateChanged,
              (bool),
              (override));
  MOCK_METHOD(void,
              OnMemoryBankEntryAdded,
              (const context_hub::MemoryBankEntry&),
              (override));
  MOCK_METHOD(void,
              OnMemoryBankEntryUpdated,
              (int64_t,
               browser::context_hub::mojom::MemoryBankEntryAnnotationsPtr),
              (override));
  MOCK_METHOD(void,
              OnMemoryBankEntriesDeleted,
              (const std::vector<int64_t>&),
              (override));
  MOCK_METHOD(void,
              OnTranscriptUpdate,
              (const std::string&, base::TimeDelta, bool),
              (override));
  MOCK_METHOD(void, OnSkillRecordingStarted, (), (override));
  MOCK_METHOD(void,
              OnSkillRecordingActionUpdated,
              (uint32_t, browser::context_hub::mojom::SkillRecordingActionPtr),
              (override));
  MOCK_METHOD(void,
              OnSkillRecordingStopped,
              (browser::context_hub::mojom::SkillRecordingSessionDataPtr),
              (override));
  MOCK_METHOD(void,
              OnAutoTabGroupsPreferencesChanged,
              (const std::string&,
               browser::context_hub::mojom::PreferencesChangeSource),
              (override));

 private:
  mojo::Receiver<browser::context_hub::mojom::Page> receiver_{this};
};

class ContextHubPageHandlerTest : public testing::Test {
 public:
  ContextHubPageHandlerTest()
      : feature_list_(CreateScopedFeatureList()),
        create_services_subscription_(
            BrowserContextDependencyManager::GetInstance()
                ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                    &ContextHubPageHandlerTest::
                        OnWillCreateBrowserContextKeyedServices,
                    base::Unretained(this)))) {}

  void OnWillCreateBrowserContextKeyedServices(
      content::BrowserContext* browser_context) {
    Profile* profile = Profile::FromBrowserContext(browser_context);
    profile->GetPrefs()->SetTime(prefs::kContextHubLastAutoTodosGenerationTime,
                                 base::Time::Now());

    tab_groups::TabGroupSyncServiceFactory::GetInstance()->SetTestingFactory(
        browser_context,
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<tab_groups::FakeTabGroupSyncService>();
        }));
    PersonalContextServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        browser_context,
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              personal_context::MockPersonalContextService>();
        }));
    OptimizationGuideKeyedServiceFactory::GetInstance()
        ->SetTestingFactoryAndUse(
            browser_context,
            base::BindRepeating([](content::BrowserContext* context)
                                    -> std::unique_ptr<KeyedService> {
              return std::make_unique<MockOptimizationGuideKeyedService>();
            }));
    HistoryServiceFactory::GetInstance()->SetTestingFactory(
        browser_context, base::BindRepeating(&BuildMockHistoryService));
    ContextHubServiceFactory::GetInstance()->SetTestingFactory(
        browser_context,
        base::BindLambdaForTesting([this](content::BrowserContext* context)
                                       -> std::unique_ptr<KeyedService> {
          Profile* profile = Profile::FromBrowserContext(context);
          auto backend = std::make_unique<ContextHubBackendImpl>(
              profile->GetPath().Append(FILE_PATH_LITERAL("ContextHub.db")));
          auto memory_bank = std::make_unique<DatabaseMemoryBank>(*backend);
          return std::make_unique<ContextHubService>(
              profile, IdentityManagerFactory::GetForProfile(profile),
              PersonalContextServiceFactory::GetForProfile(profile),
              OptimizationGuideKeyedServiceFactory::GetForProfile(profile),
              tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile),
              page_content_annotations::PageContentExtractionServiceFactory::
                  GetForProfile(profile),
              &embedder_, &embedder_metadata_provider_, std::move(memory_bank),
              std::make_unique<InMemoryTabGroupStore>(), std::move(backend),
              std::make_unique<InMemoryAutoTodosStore>(),
              /*model_broker_client=*/nullptr);
        }));
#if !BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(IS_CHROMEOS)
    CrosSpeechRecognitionServiceFactory::GetInstanceForTest()
        ->SetTestingFactory(
            browser_context,
            BrowserContextKeyedServiceFactory::TestingFactory());
#else
    SpeechRecognitionServiceFactory::GetInstanceForTest()->SetTestingFactory(
        browser_context, BrowserContextKeyedServiceFactory::TestingFactory());
#endif
#endif
  }

  void SetUp() override {
    testing::Test::SetUp();

    profile_.GetPrefs()->SetTime(prefs::kContextHubLastAutoTodosGenerationTime,
                                 base::Time::Now());

#if !BUILDFLAG(IS_ANDROID)
    ui::TestClipboard::CreateForCurrentThread();

    // Override DIR_TEMP before constructing the handler so
    // CopyAttachmentsToClipboard and startup pruning use an isolated per-test
    // temp directory.
    ASSERT_TRUE(scoped_temp_dir_.CreateUniqueTempDir());
    temp_dir_override_ = std::make_unique<base::ScopedPathOverride>(
        base::DIR_TEMP, scoped_temp_dir_.GetPath());

    auto mock_tab_provider = std::make_unique<MockTabProvider>();
    mock_tab_provider_ = mock_tab_provider.get();
    handler_ = std::make_unique<ContextHubPageHandler>(
        mock_page_.BindAndGetRemote(),
        mojo::PendingReceiver<browser::context_hub::mojom::PageHandler>(),
        &profile_, nullptr, std::move(mock_tab_provider));
#else
    handler_ = std::make_unique<ContextHubPageHandler>(
        mock_page_.BindAndGetRemote(),
        mojo::PendingReceiver<browser::context_hub::mojom::PageHandler>(),
        &profile_, nullptr, nullptr);
#endif
    mock_page_.Flush();
  }

  void TearDown() override {
#if !BUILDFLAG(IS_ANDROID)
    ui::Clipboard::DestroyClipboardForCurrentThread();
    mock_tab_provider_ = nullptr;
#endif
    handler_.reset();
    testing::Test::TearDown();
  }

 protected:
  static base::test::ScopedFeatureList CreateScopedFeatureList() {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {features::kContextHub, features::kMemoryBanks,
         launchpad::features::kLaunchpad,
         browser::context_hub::mojom::kAutoTabGroups,
         browser::context_hub::mojom::kAutoTodos,
         browser::context_hub::mojom::kSmartSearch,
         browser::context_hub::mojom::kTopics,
#if !BUILDFLAG(IS_ANDROID)
         browser::context_hub::mojom::kMemoryBanksSearchPalette,
         browser::context_hub::mojom::kRecordReplay,
#endif
         optimization_guide::features::kOptimizationHints},
        {});
    return feature_list;
  }

  personal_context::MockPersonalContextService* GetMockService() {
    return static_cast<personal_context::MockPersonalContextService*>(
        PersonalContextServiceFactory::GetForProfile(&profile_));
  }

  MockOptimizationGuideKeyedService* GetMockOptimizationGuideService() {
    return static_cast<MockOptimizationGuideKeyedService*>(
        OptimizationGuideKeyedServiceFactory::GetForProfile(&profile_));
  }

  MockHistoryService* GetMockHistoryService() {
    return static_cast<MockHistoryService*>(
        HistoryServiceFactory::GetForProfile(
            &profile_, ServiceAccessType::EXPLICIT_ACCESS));
  }

  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  base::CallbackListSubscription create_services_subscription_;

  struct EnsureFactories {
    EnsureFactories() {
      ContextHubServiceFactory::GetInstance();
      LaunchpadServiceFactory::GetInstance();
    }
  } ensure_factories_;
  // Declared before `profile_` so they outlive any `ContextHubService` bound
  // to `profile_`.
  passage_embeddings::TestEmbedder embedder_;
  passage_embeddings::TestEmbedderMetadataProvider embedder_metadata_provider_;
  TestingProfile profile_;
#if !BUILDFLAG(IS_ANDROID)
  raw_ptr<MockTabProvider> mock_tab_provider_ = nullptr;
  base::ScopedTempDir scoped_temp_dir_;
  std::unique_ptr<base::ScopedPathOverride> temp_dir_override_;
#endif
  MockPage mock_page_;
  std::unique_ptr<ContextHubPageHandler> handler_;
};

TEST_F(ContextHubPageHandlerTest, GenerateFirstPartyAutoTodos_Success) {
  personal_context::proto::AutoTodosResponse response;
  personal_context::proto::AutoTodoItem* todo = response.add_todos();
  todo->set_title("Test Title");
  todo->set_description("Test Description");
  todo->set_actionable_url("https://example.com/action");
  todo->set_importance_score(0.85f);

  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  EXPECT_CALL(mock_page_, OnFirstPartyAutoTodosGenerationStateChanged(true));
  // Notification after adding the todos.
  EXPECT_CALL(mock_page_, OnAutoTodosChanged(Not(IsEmpty())))
      .WillOnce([](const std::vector<context_hub::AutoTodoEntry>& todos) {
        ASSERT_EQ(todos.size(), 1u);
        EXPECT_EQ(todos[0].title, "Test Title");
        EXPECT_EQ(todos[0].description, "Test Description");
        EXPECT_FLOAT_EQ(todos[0].importance_score, 0.85f);
        ASSERT_TRUE(todos[0].is_first_party());
        const auto& first_party =
            std::get<context_hub::FirstPartyData>(todos[0].data);
        EXPECT_EQ(first_party.actionable_url,
                  GURL("https://example.com/action"));
        EXPECT_TRUE(first_party.source_references.empty());
      });
  EXPECT_CALL(mock_page_, OnFirstPartyAutoTodosGenerationStateChanged(false));

  base::test::TestFuture<bool> future;
  handler_->GenerateFirstPartyAutoTodos(future.GetCallback());
  EXPECT_TRUE(future.Get());
  mock_page_.Flush();
}

TEST_F(ContextHubPageHandlerTest,
       GenerateFirstPartyAutoTodos_WithSourceReferences) {
  personal_context::proto::AutoTodosResponse response;
  personal_context::proto::AutoTodoItem* todo = response.add_todos();
  todo->set_title("Test Title");
  todo->set_description("Test Description");
  todo->set_actionable_url("https://example.com/action2");

  personal_context::proto::SourceReference* ref_gmail1 =
      todo->add_source_references();
  ref_gmail1->mutable_gmail()->set_message_url(
      "https://mail.google.com/mail/u/0/#inbox/123");
  ref_gmail1->mutable_gmail()->set_subject("Subject 1");

  personal_context::proto::SourceReference* ref_gmail2 =
      todo->add_source_references();
  ref_gmail2->mutable_gmail()->set_message_url(
      "https://mail.google.com/mail/u/0/#inbox/456");
  ref_gmail2->mutable_gmail()->set_subject("Subject 2");

  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  EXPECT_CALL(mock_page_, OnFirstPartyAutoTodosGenerationStateChanged(true));
  // Notification after adding the todos.
  EXPECT_CALL(mock_page_, OnAutoTodosChanged(Not(IsEmpty())))
      .WillOnce([](const std::vector<context_hub::AutoTodoEntry>& todos) {
        ASSERT_EQ(todos.size(), 1u);
        EXPECT_EQ(todos[0].title, "Test Title");
        EXPECT_EQ(todos[0].description, "Test Description");
        ASSERT_TRUE(todos[0].is_first_party());
        const auto& first_party =
            std::get<context_hub::FirstPartyData>(todos[0].data);
        EXPECT_EQ(first_party.actionable_url,
                  GURL("https://example.com/action2"));
        ASSERT_EQ(first_party.source_references.size(), 2u);
        EXPECT_THAT(first_party.source_references[0],
                    ::testing::VariantWith<GmailReference>(::testing::FieldsAre(
                        GURL("https://mail.google.com/mail/u/0/#inbox/123"),
                        "Subject 1")));
        EXPECT_THAT(first_party.source_references[1],
                    ::testing::VariantWith<GmailReference>(::testing::FieldsAre(
                        GURL("https://mail.google.com/mail/u/0/#inbox/456"),
                        "Subject 2")));
      });
  EXPECT_CALL(mock_page_, OnFirstPartyAutoTodosGenerationStateChanged(false));

  base::test::TestFuture<bool> future;
  handler_->GenerateFirstPartyAutoTodos(future.GetCallback());
  EXPECT_TRUE(future.Get());
  mock_page_.Flush();
}

TEST_F(ContextHubPageHandlerTest, GenerateFirstPartyAutoTodos_Failure) {
  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::unexpected(
              personal_context::ContextMemoryError::FromExecutionError(
                  personal_context::ContextMemoryError::ExecutionError::
                      kUnknown)))));

  EXPECT_CALL(mock_page_, OnFirstPartyAutoTodosGenerationStateChanged(true));
  EXPECT_CALL(mock_page_, OnAutoTodosChanged(_)).Times(0);
  EXPECT_CALL(mock_page_, OnFirstPartyAutoTodosGenerationStateChanged(false));

  base::test::TestFuture<bool> future;
  handler_->GenerateFirstPartyAutoTodos(future.GetCallback());
  EXPECT_FALSE(future.Get());
  mock_page_.Flush();
}

TEST_F(ContextHubPageHandlerTest, GenerateFirstPartyAutoTodos_Empty) {
  personal_context::proto::AutoTodosResponse response;

  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  EXPECT_CALL(mock_page_, OnFirstPartyAutoTodosGenerationStateChanged(true));
  EXPECT_CALL(mock_page_, OnAutoTodosChanged(IsEmpty()));
  EXPECT_CALL(mock_page_, OnFirstPartyAutoTodosGenerationStateChanged(false));

  base::test::TestFuture<bool> future;
  handler_->GenerateFirstPartyAutoTodos(future.GetCallback());
  EXPECT_TRUE(future.Get());
  mock_page_.Flush();
}

TEST_F(ContextHubPageHandlerTest, GenerateTasks_Success) {
  personal_context::proto::AutoTodosResponse response;
  personal_context::proto::AutoTodoItem* todo = response.add_todos();
  todo->set_id("task-id-1");
  todo->set_title("Test Task Title");
  todo->set_description("Test Task Description");
  todo->set_actionable_url("https://example.com/action");
  todo->set_importance_score(0.85f);

  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  {
    testing::InSequence s;
    EXPECT_CALL(mock_page_,
                OnTasksGenerationStateChanged(Field(
                    &launchpad::TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(mock_page_, OnTasksChanged(_));
    EXPECT_CALL(
        mock_page_,
        OnTasksGenerationStateChanged(AllOf(
            Field(&launchpad::TasksGenerationMetadata::is_generating, false),
            Field(&launchpad::TasksGenerationMetadata::last_generation_time,
                  Not(std::nullopt)),
            Field(&launchpad::TasksGenerationMetadata::has_error, false))));
  }

  base::test::TestFuture<
      const std::optional<std::vector<launchpad::LaunchpadTask>>&>
      future;
  handler_->GenerateTasks(future.GetCallback());

  const std::optional<std::vector<launchpad::LaunchpadTask>>& tasks =
      future.Get();
  mock_page_.Flush();
  ASSERT_TRUE(tasks.has_value());
  ASSERT_EQ(tasks->size(), 1u);
  EXPECT_EQ((*tasks)[0].id, "task-id-1");
  EXPECT_EQ((*tasks)[0].title, "Test Task Title");
  EXPECT_EQ((*tasks)[0].description, "Test Task Description");
  EXPECT_EQ((*tasks)[0].status, launchpad::LaunchpadTask::Status::kActive);
  EXPECT_FLOAT_EQ((*tasks)[0].importance_score, 0.85f);
  EXPECT_EQ((*tasks)[0].actionable_url, GURL("https://example.com/action"));
  EXPECT_TRUE((*tasks)[0].source_references.empty());
}

TEST_F(ContextHubPageHandlerTest, GenerateTasks_WithSourceReferences) {
  personal_context::proto::AutoTodosResponse response;
  personal_context::proto::AutoTodoItem* todo = response.add_todos();
  todo->set_id("task-id-2");
  todo->set_title("Test Task Title");
  todo->set_description("Test Task Description");
  todo->set_actionable_url("https://example.com/action2");

  personal_context::proto::SourceReference* ref_gmail =
      todo->add_source_references();
  ref_gmail->mutable_gmail()->mutable_message_urls()->set_desktop_web_url(
      "https://mail.google.com/mail/u/0/#inbox/123");
  ref_gmail->mutable_gmail()->set_subject("Subject 1");

  personal_context::proto::SourceReference* ref_history =
      todo->add_source_references();
  ref_history->mutable_chrome_history_entry()->set_url(
      "https://example.com/history");
  ref_history->mutable_chrome_history_entry()->set_title("History Title");
  ref_history->mutable_chrome_history_entry()
      ->mutable_visit_timestamp()
      ->set_seconds(1700000000);

  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  {
    testing::InSequence s;
    EXPECT_CALL(mock_page_,
                OnTasksGenerationStateChanged(Field(
                    &launchpad::TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(mock_page_, OnTasksChanged(_));
    EXPECT_CALL(
        mock_page_,
        OnTasksGenerationStateChanged(AllOf(
            Field(&launchpad::TasksGenerationMetadata::is_generating, false),
            Field(&launchpad::TasksGenerationMetadata::last_generation_time,
                  Not(std::nullopt)),
            Field(&launchpad::TasksGenerationMetadata::has_error, false))));
  }

  base::test::TestFuture<
      const std::optional<std::vector<launchpad::LaunchpadTask>>&>
      future;
  handler_->GenerateTasks(future.GetCallback());

  const std::optional<std::vector<launchpad::LaunchpadTask>>& tasks =
      future.Get();
  mock_page_.Flush();
  ASSERT_TRUE(tasks.has_value());
  ASSERT_EQ(tasks->size(), 1u);
  EXPECT_EQ((*tasks)[0].id, "task-id-2");
  EXPECT_EQ((*tasks)[0].actionable_url, GURL("https://example.com/action2"));
  ASSERT_EQ((*tasks)[0].source_references.size(), 2u);
  EXPECT_THAT(
      (*tasks)[0].source_references[0],
      VariantWith<launchpad::GmailReference>(FieldsAre(
          GURL("https://mail.google.com/mail/u/0/#inbox/123"), "Subject 1")));
  EXPECT_THAT((*tasks)[0].source_references[1],
              VariantWith<launchpad::ChromeHistoryEntry>(FieldsAre(
                  GURL("https://example.com/history"), "History Title",
                  base::Time::FromSecondsSinceUnixEpoch(1700000000))));
}

TEST_F(ContextHubPageHandlerTest, GenerateTasks_Empty) {
  personal_context::proto::AutoTodosResponse response;

  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  {
    testing::InSequence s;
    EXPECT_CALL(mock_page_,
                OnTasksGenerationStateChanged(Field(
                    &launchpad::TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(mock_page_, OnTasksChanged(IsEmpty()));
    EXPECT_CALL(
        mock_page_,
        OnTasksGenerationStateChanged(AllOf(
            Field(&launchpad::TasksGenerationMetadata::is_generating, false),
            Field(&launchpad::TasksGenerationMetadata::last_generation_time,
                  Not(std::nullopt)),
            Field(&launchpad::TasksGenerationMetadata::has_error, false))));
  }

  base::test::TestFuture<
      const std::optional<std::vector<launchpad::LaunchpadTask>>&>
      future;
  handler_->GenerateTasks(future.GetCallback());

  const std::optional<std::vector<launchpad::LaunchpadTask>>& tasks =
      future.Get();
  mock_page_.Flush();
  ASSERT_TRUE(tasks.has_value());
  EXPECT_TRUE(tasks->empty());
}

TEST_F(ContextHubPageHandlerTest, GenerateTasks_LaunchpadDisabled) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(launchpad::features::kLaunchpad);

  TestingProfile disabled_profile;
  ASSERT_EQ(LaunchpadServiceFactory::GetForProfile(&disabled_profile), nullptr);

  MockPage disabled_page;
  ContextHubPageHandler disabled_handler(
      disabled_page.BindAndGetRemote(),
      mojo::PendingReceiver<browser::context_hub::mojom::PageHandler>(),
      &disabled_profile, nullptr, nullptr);

  base::test::TestFuture<
      const std::optional<std::vector<launchpad::LaunchpadTask>>&>
      future;
  disabled_handler.GenerateTasks(future.GetCallback());
  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(ContextHubPageHandlerTest, GenerateTasks_Failure) {
  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::unexpected(
              personal_context::ContextMemoryError::FromExecutionError(
                  personal_context::ContextMemoryError::ExecutionError::
                      kUnknown)))));

  {
    testing::InSequence s;
    EXPECT_CALL(mock_page_,
                OnTasksGenerationStateChanged(Field(
                    &launchpad::TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(
        mock_page_,
        OnTasksGenerationStateChanged(AllOf(
            Field(&launchpad::TasksGenerationMetadata::is_generating, false),
            Field(&launchpad::TasksGenerationMetadata::last_generation_time,
                  std::nullopt),
            Field(&launchpad::TasksGenerationMetadata::has_error, true))));
  }
  EXPECT_CALL(mock_page_, OnTasksChanged(_)).Times(0);

  base::test::TestFuture<
      const std::optional<std::vector<launchpad::LaunchpadTask>>&>
      future;
  handler_->GenerateTasks(future.GetCallback());
  EXPECT_FALSE(future.Get().has_value());
  mock_page_.Flush();
}

TEST_F(ContextHubPageHandlerTest, GetTasks_Empty) {
  base::test::TestFuture<const std::vector<launchpad::LaunchpadTask>&,
                         const launchpad::TasksGenerationMetadata&>
      future;
  handler_->GetTasks(future.GetCallback());
  EXPECT_TRUE(future.Get<0>().empty());
  EXPECT_FALSE(future.Get<1>().is_generating);
  EXPECT_FALSE(future.Get<1>().last_generation_time.has_value());
  EXPECT_FALSE(future.Get<1>().has_error);
}

TEST_F(ContextHubPageHandlerTest, GetTasks_ReturnsCachedTasks) {
  personal_context::proto::AutoTodosResponse response;
  personal_context::proto::AutoTodoItem* todo = response.add_todos();
  todo->set_id("task-id-1");
  todo->set_title("Cached Task Title");
  todo->set_description("Cached Task Description");

  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  {
    testing::InSequence s;
    EXPECT_CALL(mock_page_,
                OnTasksGenerationStateChanged(Field(
                    &launchpad::TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(mock_page_, OnTasksChanged(_));
    EXPECT_CALL(
        mock_page_,
        OnTasksGenerationStateChanged(AllOf(
            Field(&launchpad::TasksGenerationMetadata::is_generating, false),
            Field(&launchpad::TasksGenerationMetadata::last_generation_time,
                  Not(std::nullopt)),
            Field(&launchpad::TasksGenerationMetadata::has_error, false))));
  }

  base::test::TestFuture<
      const std::optional<std::vector<launchpad::LaunchpadTask>>&>
      gen_future;
  handler_->GenerateTasks(gen_future.GetCallback());
  ASSERT_TRUE(gen_future.Get().has_value());
  mock_page_.Flush();

  base::test::TestFuture<const std::vector<launchpad::LaunchpadTask>&,
                         const launchpad::TasksGenerationMetadata&>
      get_future;
  handler_->GetTasks(get_future.GetCallback());
  const std::vector<launchpad::LaunchpadTask>& tasks = get_future.Get<0>();
  ASSERT_EQ(tasks.size(), 1u);
  EXPECT_EQ(tasks[0].id, "task-id-1");
  EXPECT_EQ(tasks[0].title, "Cached Task Title");
  EXPECT_EQ(tasks[0].description, "Cached Task Description");
  EXPECT_FALSE(get_future.Get<1>().is_generating);
  EXPECT_TRUE(get_future.Get<1>().last_generation_time.has_value());
  EXPECT_FALSE(get_future.Get<1>().has_error);
}

TEST_F(ContextHubPageHandlerTest, GetTasks_LaunchpadDisabled) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(launchpad::features::kLaunchpad);

  TestingProfile disabled_profile;
  ASSERT_EQ(LaunchpadServiceFactory::GetForProfile(&disabled_profile), nullptr);

  MockPage disabled_page;
  ContextHubPageHandler disabled_handler(
      disabled_page.BindAndGetRemote(),
      mojo::PendingReceiver<browser::context_hub::mojom::PageHandler>(),
      &disabled_profile, nullptr, nullptr);

  base::test::TestFuture<const std::vector<launchpad::LaunchpadTask>&,
                         const launchpad::TasksGenerationMetadata&>
      future;
  disabled_handler.GetTasks(future.GetCallback());
  EXPECT_TRUE(future.Get<0>().empty());
  EXPECT_FALSE(future.Get<1>().is_generating);
  EXPECT_FALSE(future.Get<1>().last_generation_time.has_value());
  EXPECT_FALSE(future.Get<1>().has_error);
}

TEST_F(ContextHubPageHandlerTest, GetTasks_TracksInFlightGenerationState) {
  base::test::TestFuture<const std::vector<launchpad::LaunchpadTask>&,
                         const launchpad::TasksGenerationMetadata&>
      initial_future;
  handler_->GetTasks(initial_future.GetCallback());
  EXPECT_TRUE(initial_future.Get<0>().empty());
  EXPECT_FALSE(initial_future.Get<1>().is_generating);
  EXPECT_FALSE(initial_future.Get<1>().last_generation_time.has_value());
  EXPECT_FALSE(initial_future.Get<1>().has_error);

  launchpad::LaunchpadService* service =
      LaunchpadServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  personal_context::FetchContextCallback saved_callback;
  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce([&](personal_context::proto::ContextMemoryFeature,
                    const google::protobuf::MessageLite&,
                    const personal_context::ContextMemoryRequestOptions&,
                    personal_context::FetchContextCallback callback) {
        saved_callback = std::move(callback);
      });

  {
    testing::InSequence s;
    EXPECT_CALL(mock_page_,
                OnTasksGenerationStateChanged(Field(
                    &launchpad::TasksGenerationMetadata::is_generating, true)));
    EXPECT_CALL(mock_page_, OnTasksChanged(_));
    EXPECT_CALL(
        mock_page_,
        OnTasksGenerationStateChanged(AllOf(
            Field(&launchpad::TasksGenerationMetadata::is_generating, false),
            Field(&launchpad::TasksGenerationMetadata::last_generation_time,
                  Not(std::nullopt)),
            Field(&launchpad::TasksGenerationMetadata::has_error, false))));
  }

  service->GenerateTasks(base::DoNothing());
  mock_page_.Flush();

  base::test::TestFuture<const std::vector<launchpad::LaunchpadTask>&,
                         const launchpad::TasksGenerationMetadata&>
      in_flight_future;
  handler_->GetTasks(in_flight_future.GetCallback());
  EXPECT_TRUE(in_flight_future.Get<0>().empty());
  EXPECT_TRUE(in_flight_future.Get<1>().is_generating);
  EXPECT_FALSE(in_flight_future.Get<1>().last_generation_time.has_value());
  EXPECT_FALSE(in_flight_future.Get<1>().has_error);

  personal_context::proto::AutoTodosResponse response;
  response.add_todos()->set_id("task-id-1");
  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());
  std::move(saved_callback)
      .Run(personal_context::FetchContextResult(
          base::ok(std::move(any_response))));
  mock_page_.Flush();

  base::test::TestFuture<const std::vector<launchpad::LaunchpadTask>&,
                         const launchpad::TasksGenerationMetadata&>
      done_future;
  handler_->GetTasks(done_future.GetCallback());
  ASSERT_EQ(done_future.Get<0>().size(), 1u);
  EXPECT_FALSE(done_future.Get<1>().is_generating);
  EXPECT_TRUE(done_future.Get<1>().last_generation_time.has_value());
  EXPECT_FALSE(done_future.Get<1>().has_error);
}

TEST_F(ContextHubPageHandlerTest, InitialStatePushedIfGenerationInFlight) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  EXPECT_CALL(mock_page_, OnFirstPartyAutoTodosGenerationStateChanged(true));
  personal_context::FetchContextCallback saved_callback;
  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce([&](personal_context::proto::ContextMemoryFeature,
                    const google::protobuf::MessageLite&,
                    const personal_context::ContextMemoryRequestOptions&,
                    personal_context::FetchContextCallback callback) {
        saved_callback = std::move(callback);
      });

  // Start generation in the background service directly.
  service->GenerateFirstPartyAutoTodos(base::DoNothing());
  EXPECT_TRUE(service->IsGeneratingFirstPartyAutoTodos());

  // Create a new handler as if opening a new WebUI tab while generation is in
  // flight.
  MockPage new_mock_page;
  EXPECT_CALL(new_mock_page, OnFirstPartyAutoTodosGenerationStateChanged(true));

  auto new_handler = std::make_unique<ContextHubPageHandler>(
      new_mock_page.BindAndGetRemote(),
      mojo::PendingReceiver<browser::context_hub::mojom::PageHandler>(),
      &profile_, nullptr, nullptr);
  new_mock_page.Flush();

  // Complete generation to ensure all observers receive the false event and
  // state is cleaned up.
  EXPECT_CALL(mock_page_, OnFirstPartyAutoTodosGenerationStateChanged(false));
  EXPECT_CALL(new_mock_page,
              OnFirstPartyAutoTodosGenerationStateChanged(false));
  std::move(saved_callback)
      .Run(personal_context::FetchContextResult(base::unexpected(
          personal_context::ContextMemoryError::FromExecutionError(
              personal_context::ContextMemoryError::ExecutionError::
                  kUnknown))));
  mock_page_.Flush();
  new_mock_page.Flush();
}

TEST(ContextHubMojomTraitsTest, StatusSerialization) {
  for (auto status : {context_hub::AutoTodoEntry::Status::kActive,
                      context_hub::AutoTodoEntry::Status::kCompleted,
                      context_hub::AutoTodoEntry::Status::kDismissed}) {
    context_hub::AutoTodoEntry::Status output;
    ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
                browser::context_hub::mojom::AutoTodoStatus>(status, output));
    EXPECT_EQ(output, status);
  }
}

TEST(ContextHubMojomTraitsTest, GroupTypeSerialization) {
  for (auto group_type :
       {context_hub::ThirdPartyData::GroupType::kNoMatch,
        context_hub::ThirdPartyData::GroupType::kNudgeToClose,
        context_hub::ThirdPartyData::GroupType::kReadingList,
        context_hub::ThirdPartyData::GroupType::kUnfinishedAction,
        context_hub::ThirdPartyData::GroupType::kShoppingCart}) {
    context_hub::ThirdPartyData::GroupType output;
    ASSERT_TRUE(
        mojo::test::SerializeAndDeserialize<
            browser::context_hub::mojom::AutoTodoGroup>(group_type, output));
    EXPECT_EQ(output, group_type);
  }
}

TEST(ContextHubMojomTraitsTest, GmailReferenceSerialization) {
  context_hub::GmailReference input{
      .url = GURL("https://mail.google.com/mail/u/0/#inbox/123"),
      .subject = "Test Subject",
  };
  context_hub::GmailReference output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::GmailReference>(input, output));
  EXPECT_EQ(output.url, GURL("https://mail.google.com/mail/u/0/#inbox/123"));
  EXPECT_EQ(output.subject, "Test Subject");
}

TEST(ContextHubMojomTraitsTest, SourceReferenceSerialization) {
  context_hub::SourceReference input = context_hub::GmailReference{
      .url = GURL("https://mail.google.com/mail/u/0/#inbox/123"),
      .subject = "Test Subject",
  };
  context_hub::SourceReference output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::SourceReference>(input, output));
  EXPECT_THAT(output,
              ::testing::VariantWith<GmailReference>(::testing::FieldsAre(
                  GURL("https://mail.google.com/mail/u/0/#inbox/123"),
                  "Test Subject")));
}

TEST(ContextHubMojomTraitsTest,
     SourceReferenceSerialization_ChromeHistoryEntry) {
  const base::Time visit_time =
      base::Time::FromMillisecondsSinceUnixEpoch(1700000000000);
  context_hub::SourceReference input = context_hub::ChromeHistoryEntry{
      .url = GURL("https://example.com/history"),
      .title = "History Page Title",
      .visit_timestamp = visit_time,
  };
  context_hub::SourceReference output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::SourceReference>(input, output));
  EXPECT_THAT(output,
              ::testing::VariantWith<ChromeHistoryEntry>(
                  ::testing::FieldsAre(GURL("https://example.com/history"),
                                       "History Page Title", visit_time)));
}

TEST(ContextHubMojomTraitsTest, SourceReferenceSerialization_SearchQuery) {
  const base::Time search_time =
      base::Time::FromMillisecondsSinceUnixEpoch(1700000000000);
  context_hub::SourceReference input = context_hub::SearchQuery{
      .query = "renew passport online",
      .search_url = GURL("https://www.google.com/search?q=renew+passport"),
      .timestamp = search_time,
  };
  context_hub::SourceReference output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::SourceReference>(input, output));
  EXPECT_THAT(output,
              ::testing::VariantWith<SearchQuery>(::testing::FieldsAre(
                  "renew passport online",
                  GURL("https://www.google.com/search?q=renew+passport"),
                  search_time)));
}

TEST(ContextHubMojomTraitsTest, SmartSearchResultSerialization) {
  personal_context::proto::SmartSearchItem input;
  input.set_description("Document discussing project plan.");
  personal_context::proto::DriveFile* drive_ref =
      input.add_source_references()->mutable_drive();
  drive_ref->set_name("Project Plan 2026");
  drive_ref->set_url("https://docs.google.com/document/d/123");

  personal_context::proto::SmartSearchItem output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::SmartSearchResult>(input, output));
  EXPECT_EQ(output.description(), "Document discussing project plan.");
  ASSERT_EQ(output.source_references_size(), 1);
  EXPECT_TRUE(output.source_references(0).has_drive());
  EXPECT_EQ(output.source_references(0).drive().name(), "Project Plan 2026");
  EXPECT_EQ(output.source_references(0).drive().url(),
            "https://docs.google.com/document/d/123");
}

TEST(ContextHubMojomTraitsTest, SmartSearchResultSerialization_GmailAndPhotos) {
  personal_context::proto::SmartSearchItem input;
  input.set_description("Results with multiple sources.");

  personal_context::proto::DriveFile* drive_ref =
      input.add_source_references()->mutable_drive();
  drive_ref->set_name("Project Plan 2026");
  drive_ref->set_url("https://docs.google.com/document/d/123");

  personal_context::proto::GmailReference* gmail_ref =
      input.add_source_references()->mutable_gmail();
  gmail_ref->set_message_url("https://mail.google.com/mail/u/0/#inbox/456");
  gmail_ref->set_subject("Project Discussion");

  personal_context::proto::PhotosReference* photos_ref =
      input.add_source_references()->mutable_photos();
  photos_ref->set_photos_url("https://photos.google.com/photo/789");

  personal_context::proto::SmartSearchItem output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::SmartSearchResult>(input, output));
  EXPECT_EQ(output.description(), "Results with multiple sources.");
  ASSERT_EQ(output.source_references_size(), 3);

  EXPECT_TRUE(output.source_references(0).has_drive());
  EXPECT_EQ(output.source_references(0).drive().name(), "Project Plan 2026");
  EXPECT_EQ(output.source_references(0).drive().url(),
            "https://docs.google.com/document/d/123");

  EXPECT_TRUE(output.source_references(1).has_gmail());
  EXPECT_EQ(output.source_references(1).gmail().message_url(),
            "https://mail.google.com/mail/u/0/#inbox/456");
  EXPECT_EQ(output.source_references(1).gmail().subject(),
            "Project Discussion");

  EXPECT_TRUE(output.source_references(2).has_photos());
  EXPECT_EQ(output.source_references(2).photos().photos_url(),
            "https://photos.google.com/photo/789");
}

TEST(ContextHubMojomTraitsTest,
     SmartSearchResultSerialization_ChromeHistoryEntry) {
  personal_context::proto::SmartSearchItem input;
  input.set_description("Result with Chrome history source.");

  personal_context::proto::ChromeHistoryEntry* history_ref =
      input.add_source_references()->mutable_chrome_history_entry();
  history_ref->set_url("https://example.com/history");
  history_ref->set_title("History Page Title");
  history_ref->mutable_visit_timestamp()->set_seconds(1700000000);
  history_ref->mutable_visit_timestamp()->set_nanos(500000000);

  personal_context::proto::SmartSearchItem output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::SmartSearchResult>(input, output));
  EXPECT_EQ(output.description(), "Result with Chrome history source.");
  ASSERT_EQ(output.source_references_size(), 1);
  ASSERT_TRUE(output.source_references(0).has_chrome_history_entry());
  EXPECT_EQ(output.source_references(0).chrome_history_entry().url(),
            "https://example.com/history");
  EXPECT_EQ(output.source_references(0).chrome_history_entry().title(),
            "History Page Title");
  EXPECT_EQ(output.source_references(0)
                .chrome_history_entry()
                .visit_timestamp()
                .seconds(),
            1700000000);
  EXPECT_EQ(output.source_references(0)
                .chrome_history_entry()
                .visit_timestamp()
                .nanos(),
            500000000);
}

TEST(ContextHubMojomTraitsTest, SmartSearchResultSerialization_SearchQuery) {
  personal_context::proto::SmartSearchItem input;
  input.set_description("Result with Search History source.");

  personal_context::proto::SearchQuery* search_ref =
      input.add_source_references()->mutable_search_query();
  search_ref->set_query("renew passport online");
  search_ref->mutable_timestamp()->set_seconds(1700000000);
  search_ref->mutable_timestamp()->set_nanos(500000000);

  personal_context::proto::SmartSearchItem output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::SmartSearchResult>(input, output));
  EXPECT_EQ(output.description(), "Result with Search History source.");
  ASSERT_EQ(output.source_references_size(), 1);
  ASSERT_TRUE(output.source_references(0).has_search_query());
  EXPECT_EQ(output.source_references(0).search_query().query(),
            "renew passport online");
  EXPECT_EQ(output.source_references(0).search_query().timestamp().seconds(),
            1700000000);
  EXPECT_EQ(output.source_references(0).search_query().timestamp().nanos(),
            500000000);
}

TEST(ContextHubMojomTraitsTest,
     SmartSearchResultSerialization_SearchQueryWithoutTimestamp) {
  personal_context::proto::SmartSearchItem input;
  input.set_description("Result with Search History source.");
  input.add_source_references()->mutable_search_query()->set_query(
      "renew passport online");

  personal_context::proto::SmartSearchItem output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::SmartSearchResult>(input, output));
  ASSERT_EQ(output.source_references_size(), 1);
  ASSERT_TRUE(output.source_references(0).has_search_query());
  EXPECT_EQ(output.source_references(0).search_query().query(),
            "renew passport online");
  // A null base::Time round-trips as an unset proto timestamp.
  EXPECT_FALSE(output.source_references(0).search_query().has_timestamp());
}

TEST(ContextHubMojomTraitsTest, FirstPartyDataSerialization) {
  context_hub::FirstPartyData input;
  input.actionable_url = GURL("https://docs.google.com/doc/123");
  input.source_references.push_back(context_hub::GmailReference{
      GURL("https://mail.google.com/mail/u/0/#inbox/123"), "Email Subject 1"});
  input.source_references.push_back(context_hub::GmailReference{
      GURL("https://mail.google.com/mail/u/0/#inbox/456"), "Email Subject 2"});

  context_hub::FirstPartyData output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::FirstPartyData>(input, output));

  EXPECT_EQ(output.actionable_url, GURL("https://docs.google.com/doc/123"));
  ASSERT_EQ(output.source_references.size(), 2u);
  EXPECT_THAT(output.source_references[0],
              ::testing::VariantWith<GmailReference>(::testing::FieldsAre(
                  GURL("https://mail.google.com/mail/u/0/#inbox/123"),
                  "Email Subject 1")));
  EXPECT_THAT(output.source_references[1],
              ::testing::VariantWith<GmailReference>(::testing::FieldsAre(
                  GURL("https://mail.google.com/mail/u/0/#inbox/456"),
                  "Email Subject 2")));
}

TEST(ContextHubMojomTraitsTest, FirstPartyDataSerialization_NullActionableUrl) {
  const base::Time visit_time =
      base::Time::FromMillisecondsSinceUnixEpoch(1700000000000);
  context_hub::FirstPartyData input;
  input.source_references.push_back(context_hub::ChromeHistoryEntry{
      .url = GURL("https://example.com/history"),
      .title = "History Page Title",
      .visit_timestamp = visit_time,
  });

  context_hub::FirstPartyData output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::FirstPartyData>(input, output));

  EXPECT_FALSE(output.actionable_url.has_value());
  ASSERT_EQ(output.source_references.size(), 1u);
  EXPECT_THAT(output.source_references[0],
              ::testing::VariantWith<ChromeHistoryEntry>(
                  ::testing::FieldsAre(GURL("https://example.com/history"),
                                       "History Page Title", visit_time)));
}

TEST(ContextHubMojomTraitsTest, ThirdPartyDataSerialization) {
  context_hub::ThirdPartyData input;
  input.tab_id = 98765;
  input.last_active_timestamp =
      base::Time::FromMillisecondsSinceUnixEpoch(1700000000000);
  input.group_type = context_hub::ThirdPartyData::GroupType::kNudgeToClose;

  context_hub::ThirdPartyData output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::ThirdPartyData>(input, output));

  EXPECT_EQ(output.tab_id, 98765);
  EXPECT_EQ(output.last_active_timestamp,
            base::Time::FromMillisecondsSinceUnixEpoch(1700000000000));
  EXPECT_EQ(output.group_type,
            context_hub::ThirdPartyData::GroupType::kNudgeToClose);
}

TEST(ContextHubMojomTraitsTest, AutoTodoDataSerialization_FirstParty) {
  context_hub::FirstPartyData first_party;
  first_party.actionable_url = GURL("https://docs.google.com/doc/123");
  first_party.source_references.push_back(context_hub::GmailReference{
      GURL("https://mail.google.com/mail/u/0/#inbox/123"), "Email Subject"});
  std::variant<context_hub::FirstPartyData, context_hub::ThirdPartyData> input =
      std::move(first_party);

  std::variant<context_hub::FirstPartyData, context_hub::ThirdPartyData> output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::AutoTodoData>(input, output));

  ASSERT_TRUE(std::holds_alternative<context_hub::FirstPartyData>(output));
  const auto& out_first_party = std::get<context_hub::FirstPartyData>(output);
  EXPECT_EQ(out_first_party.actionable_url,
            GURL("https://docs.google.com/doc/123"));
  ASSERT_EQ(out_first_party.source_references.size(), 1u);
  EXPECT_THAT(out_first_party.source_references[0],
              ::testing::VariantWith<GmailReference>(::testing::FieldsAre(
                  GURL("https://mail.google.com/mail/u/0/#inbox/123"),
                  "Email Subject")));
}

TEST(ContextHubMojomTraitsTest, AutoTodoDataSerialization_ThirdParty) {
  context_hub::ThirdPartyData third_party;
  third_party.tab_id = 54321;
  third_party.last_active_timestamp =
      base::Time::FromMillisecondsSinceUnixEpoch(1700000000000);
  third_party.group_type = context_hub::ThirdPartyData::GroupType::kReadingList;
  std::variant<context_hub::FirstPartyData, context_hub::ThirdPartyData> input =
      std::move(third_party);

  std::variant<context_hub::FirstPartyData, context_hub::ThirdPartyData> output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::AutoTodoData>(input, output));

  ASSERT_TRUE(std::holds_alternative<context_hub::ThirdPartyData>(output));
  const auto& out_third_party = std::get<context_hub::ThirdPartyData>(output);
  EXPECT_EQ(out_third_party.tab_id, 54321);
  EXPECT_EQ(out_third_party.last_active_timestamp,
            base::Time::FromMillisecondsSinceUnixEpoch(1700000000000));
  EXPECT_EQ(out_third_party.group_type,
            context_hub::ThirdPartyData::GroupType::kReadingList);
}

TEST(ContextHubMojomTraitsTest, AutoTodoItemSerialization_FirstPartyData) {
  context_hub::AutoTodoEntry input;
  input.id = "todo_1";
  input.title = "Review Document";
  input.description = "Review the quarterly report";
  input.importance_score = 0.95f;
  input.status = context_hub::AutoTodoEntry::Status::kActive;

  context_hub::FirstPartyData first_party;
  first_party.actionable_url = GURL("https://docs.google.com/doc/123");
  first_party.source_references.push_back(context_hub::GmailReference{
      GURL("https://mail.google.com/mail/u/0/#inbox/123"), "Review Request"});
  input.data = std::move(first_party);

  context_hub::AutoTodoEntry output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::AutoTodoItem>(input, output));

  EXPECT_EQ(output.id, input.id);
  EXPECT_EQ(output.title, input.title);
  EXPECT_EQ(output.description, input.description);
  EXPECT_EQ(output.status, context_hub::AutoTodoEntry::Status::kActive);
  EXPECT_FLOAT_EQ(output.importance_score, 0.95f);
  ASSERT_TRUE(output.is_first_party());
  EXPECT_EQ(std::get<context_hub::FirstPartyData>(output.data).actionable_url,
            GURL("https://docs.google.com/doc/123"));
  ASSERT_EQ(std::get<context_hub::FirstPartyData>(output.data)
                .source_references.size(),
            1u);
  EXPECT_THAT(
      std::get<context_hub::FirstPartyData>(output.data).source_references[0],
      ::testing::VariantWith<GmailReference>(::testing::FieldsAre(
          GURL("https://mail.google.com/mail/u/0/#inbox/123"),
          "Review Request")));
}

TEST(ContextHubMojomTraitsTest, AutoTodoItemSerialization_ThirdPartyData) {
  context_hub::AutoTodoEntry input;
  input.id = "todo_2";
  input.title = "Tab Todo";
  input.description = "Resume working on tab";
  input.importance_score = 0.75f;
  input.status = context_hub::AutoTodoEntry::Status::kCompleted;

  context_hub::ThirdPartyData third_party;
  third_party.tab_id = 12345;
  third_party.last_active_timestamp =
      base::Time::FromMillisecondsSinceUnixEpoch(1700000000000);
  third_party.group_type =
      context_hub::ThirdPartyData::GroupType::kUnfinishedAction;
  input.data = std::move(third_party);

  context_hub::AutoTodoEntry output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::AutoTodoItem>(input, output));

  EXPECT_EQ(output.id, input.id);
  EXPECT_EQ(output.title, input.title);
  EXPECT_EQ(output.description, input.description);
  EXPECT_EQ(output.status, context_hub::AutoTodoEntry::Status::kCompleted);
  EXPECT_FLOAT_EQ(output.importance_score, 0.75f);
  ASSERT_TRUE(output.is_third_party());
  EXPECT_EQ(output.tab_id(), 12345);
  EXPECT_EQ(output.group_type(),
            context_hub::ThirdPartyData::GroupType::kUnfinishedAction);
  EXPECT_EQ(
      std::get<context_hub::ThirdPartyData>(output.data).last_active_timestamp,
      base::Time::FromMillisecondsSinceUnixEpoch(1700000000000));
  EXPECT_EQ(std::get<context_hub::ThirdPartyData>(output.data).group_type,
            context_hub::ThirdPartyData::GroupType::kUnfinishedAction);
}

TEST(ContextHubMojomTraitsTest, EntryTypeSerialization) {
  for (auto entry_type : {context_hub::MemoryBankType::kTab,
                          context_hub::MemoryBankType::kTextSelection,
                          context_hub::MemoryBankType::kImage}) {
    context_hub::MemoryBankType output;
    ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
                browser::context_hub::mojom::EntryType>(entry_type, output));
    EXPECT_EQ(output, entry_type);
  }
}

TEST(ContextHubMojomTraitsTest, MemoryBankEntrySerialization) {
  context_hub::MemoryBankEntry input(
      context_hub::MemoryBankType::kTextSelection,
      GURL("https://example.com/article"), "Article Title", "Selected snippet");
  input.id = 42;
  input.timestamp = base::Time::FromMillisecondsSinceUnixEpoch(1700000000000);
  input.tags = {"research", "ai"};
  input.note = "Important note";
  input.collection = "Reading";

  context_hub::MemoryBankEntry output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::MemoryBankEntry>(input, output));

  EXPECT_EQ(output.id, 42);
  EXPECT_EQ(output.type, context_hub::MemoryBankType::kTextSelection);
  EXPECT_EQ(output.timestamp,
            base::Time::FromMillisecondsSinceUnixEpoch(1700000000000));
  EXPECT_EQ(output.url, GURL("https://example.com/article"));
  EXPECT_EQ(output.tab_title, "Article Title");
  EXPECT_EQ(output.selected_text, "Selected snippet");
  EXPECT_FALSE(output.image_url.has_value());
  EXPECT_THAT(output.tags, testing::ElementsAre("research", "ai"));
  EXPECT_EQ(output.note, "Important note");
  EXPECT_EQ(output.collection, "Reading");
}

TEST(ContextHubMojomTraitsTest, MemoryBankEntrySerialization_Image) {
  context_hub::MemoryBankEntry input(
      context_hub::MemoryBankType::kImage, GURL("https://example.com/gallery"),
      "Gallery Title",
      /*selected_text=*/std::nullopt, GURL("https://example.com/photo.png"));
  input.id = 43;
  input.timestamp = base::Time::FromMillisecondsSinceUnixEpoch(1700000000000);

  context_hub::MemoryBankEntry output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::MemoryBankEntry>(input, output));

  EXPECT_EQ(output.id, 43);
  EXPECT_EQ(output.type, context_hub::MemoryBankType::kImage);
  EXPECT_EQ(output.url, GURL("https://example.com/gallery"));
  EXPECT_EQ(output.tab_title, "Gallery Title");
  EXPECT_FALSE(output.selected_text.has_value());
  EXPECT_EQ(output.image_url, GURL("https://example.com/photo.png"));
}

TEST(ContextHubMojomTraitsTest, ChatReferenceSerialization) {
  context_hub::MemoryBankChatCitation input = {
      .title = "Example Doc",
      .url = GURL("https://example.com/doc"),
  };

  context_hub::MemoryBankChatCitation output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::ChatReference>(input, output));
  EXPECT_EQ(output.title, "Example Doc");
  EXPECT_EQ(output.url, GURL("https://example.com/doc"));
  EXPECT_FALSE(output.image_url.has_value());

  context_hub::MemoryBankChatCitation image_input = {
      .title = "Example Image",
      .url = GURL("https://example.com/page"),
      .image_url = GURL("https://example.com/image.png"),
  };
  context_hub::MemoryBankChatCitation image_output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::ChatReference>(image_input,
                                                          image_output));
  EXPECT_EQ(image_output.title, "Example Image");
  EXPECT_EQ(image_output.url, GURL("https://example.com/page"));
  EXPECT_EQ(image_output.image_url, GURL("https://example.com/image.png"));
}

TEST(ContextHubMojomTraitsTest, MemoryBankChatMessageSerialization) {
  context_hub::MemoryBankChatHistoryTurn user_input;
  user_input.turn.set_role(
      optimization_guide::proto::ChatHistoryTurn::ROLE_USER);
  user_input.turn.set_message_content("What did I read?");

  context_hub::MemoryBankChatHistoryTurn user_output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::MemoryBankChatMessage>(user_input,
                                                                  user_output));
  EXPECT_EQ(user_output.turn.role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_USER);
  EXPECT_EQ(user_output.turn.message_content(), "What did I read?");
  EXPECT_TRUE(user_output.citations.empty());

  context_hub::MemoryBankChatHistoryTurn assistant_input;
  assistant_input.turn.set_role(
      optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  assistant_input.turn.set_message_content("Summary of your memories.");
  assistant_input.citations.push_back(context_hub::MemoryBankChatCitation{
      .title = "Article 1",
      .url = GURL("https://example.com/1"),
  });

  context_hub::MemoryBankChatHistoryTurn assistant_output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<
              browser::context_hub::mojom::MemoryBankChatMessage>(
      assistant_input, assistant_output));
  EXPECT_EQ(assistant_output.turn.role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  EXPECT_EQ(assistant_output.turn.message_content(),
            "Summary of your memories.");
  ASSERT_EQ(assistant_output.citations.size(), 1u);
  EXPECT_EQ(assistant_output.citations[0].title, "Article 1");
  EXPECT_EQ(assistant_output.citations[0].url, GURL("https://example.com/1"));
}

TEST_F(ContextHubPageHandlerTest, GetAutoTodos_Empty) {
  base::test::TestFuture<const std::vector<context_hub::AutoTodoEntry>&,
                         const std::vector<context_hub::AutoTodoEntry>&,
                         const context_hub::AutoTodosGenerationMetadata&,
                         const context_hub::AutoTodosGenerationMetadata&>
      future;
  handler_->GetAutoTodos(future.GetCallback());

  auto [first_party, third_party, first_party_metadata, third_party_metadata] =
      future.Take();
  EXPECT_TRUE(first_party.empty());
  EXPECT_TRUE(third_party.empty());
  EXPECT_TRUE(first_party_metadata.last_generation_time.is_null());
  EXPECT_FALSE(first_party_metadata.has_error);
  EXPECT_TRUE(third_party_metadata.last_generation_time.is_null());
  EXPECT_FALSE(third_party_metadata.has_error);
}

TEST_F(ContextHubPageHandlerTest, GetAutoTodos_WithTodos) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  AutoTodoEntry fp_entry;
  fp_entry.id = "fp_1";
  fp_entry.title = "First Party Todo";
  fp_entry.description = "FP Description";
  fp_entry.importance_score = 0.9f;
  FirstPartyData fp_data;
  fp_data.actionable_url = GURL("https://example.com/action");
  fp_data.source_references = {
      GmailReference{GURL("https://mail.google.com/123"), "Email Subject 1"}};
  fp_entry.data = std::move(fp_data);

  base::test::TestFuture<bool> fp_future;
  service->UpdateAutoTodo(std::move(fp_entry), fp_future.GetCallback());
  ASSERT_TRUE(fp_future.Get());

  AutoTodoEntry tp_entry;
  tp_entry.id = "tp_1";
  tp_entry.title = "Third Party Todo";
  tp_entry.description = "TP Description";
  tp_entry.importance_score = 0.5f;
  tp_entry.data = ThirdPartyData{
      .tab_id = 42,
      .group_type = ThirdPartyData::GroupType::kNudgeToClose,
  };

  base::test::TestFuture<bool> tp_future;
  service->UpdateAutoTodo(std::move(tp_entry), tp_future.GetCallback());
  ASSERT_TRUE(tp_future.Get());

  base::test::TestFuture<const std::vector<context_hub::AutoTodoEntry>&,
                         const std::vector<context_hub::AutoTodoEntry>&,
                         const context_hub::AutoTodosGenerationMetadata&,
                         const context_hub::AutoTodosGenerationMetadata&>
      get_future;
  handler_->GetAutoTodos(get_future.GetCallback());

  auto [first_party, third_party, first_party_metadata, third_party_metadata] =
      get_future.Take();
  ASSERT_EQ(first_party.size(), 1u);
  EXPECT_EQ(first_party.at(0).id, "fp_1");
  EXPECT_EQ(first_party.at(0).title, "First Party Todo");
  EXPECT_EQ(first_party.at(0).description, "FP Description");
  EXPECT_EQ(first_party.at(0).importance_score, 0.9f);
  EXPECT_TRUE(first_party.at(0).is_first_party());
  const auto& fp_res_data = std::get<FirstPartyData>(first_party.at(0).data);
  EXPECT_EQ(fp_res_data.actionable_url, GURL("https://example.com/action"));
  ASSERT_EQ(fp_res_data.source_references.size(), 1u);
  EXPECT_THAT(fp_res_data.source_references[0],
              ::testing::VariantWith<GmailReference>(::testing::FieldsAre(
                  GURL("https://mail.google.com/123"), "Email Subject 1")));

  ASSERT_EQ(third_party.size(), 1u);
  EXPECT_EQ(third_party.at(0).id, "tp_1");
  EXPECT_EQ(third_party.at(0).title, "Third Party Todo");
  EXPECT_EQ(third_party.at(0).description, "TP Description");
  EXPECT_EQ(third_party.at(0).importance_score, 0.5f);
  EXPECT_TRUE(third_party.at(0).is_third_party());
  EXPECT_EQ(third_party.at(0).tab_id(), 42);
  EXPECT_EQ(third_party.at(0).group_type(),
            ThirdPartyData::GroupType::kNudgeToClose);
  EXPECT_TRUE(first_party_metadata.last_generation_time.is_null());
  EXPECT_FALSE(first_party_metadata.has_error);
  EXPECT_TRUE(third_party_metadata.last_generation_time.is_null());
  EXPECT_FALSE(third_party_metadata.has_error);
}

TEST_F(ContextHubPageHandlerTest, GetAutoTodos_ReturnsLastGenerationTimes) {
  // Before generation, last generation times are null.
  base::test::TestFuture<const std::vector<context_hub::AutoTodoEntry>&,
                         const std::vector<context_hub::AutoTodoEntry>&,
                         const context_hub::AutoTodosGenerationMetadata&,
                         const context_hub::AutoTodosGenerationMetadata&>
      initial_future;
  handler_->GetAutoTodos(initial_future.GetCallback());
  auto [initial_fp, initial_tp, initial_fp_metadata, initial_tp_metadata] =
      initial_future.Take();
  EXPECT_TRUE(initial_fp_metadata.last_generation_time.is_null());
  EXPECT_FALSE(initial_fp_metadata.has_error);
  EXPECT_TRUE(initial_tp_metadata.last_generation_time.is_null());
  EXPECT_FALSE(initial_tp_metadata.has_error);

  // 1. Generate First-Party Auto Todos via ContextHubService.
  personal_context::proto::AutoTodosResponse response;
  personal_context::proto::AutoTodoItem* todo = response.add_todos();
  todo->set_title("Generated Todo");
  todo->set_description("Generated Description");
  todo->set_actionable_url("https://example.com/action");
  todo->set_importance_score(0.85f);

  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));
  base::Time fp_generation_time = base::Time::Now();
  base::test::TestFuture<bool> fp_gen_future;
  handler_->GenerateFirstPartyAutoTodos(fp_gen_future.GetCallback());
  EXPECT_TRUE(fp_gen_future.Get());

  // Verify GetAutoTodos returns the updated 1P timestamp and 3P is still null.
  base::test::TestFuture<const std::vector<context_hub::AutoTodoEntry>&,
                         const std::vector<context_hub::AutoTodoEntry>&,
                         const context_hub::AutoTodosGenerationMetadata&,
                         const context_hub::AutoTodosGenerationMetadata&>
      after_fp_future;
  handler_->GetAutoTodos(after_fp_future.GetCallback());
  auto [after_fp, after_tp, after_fp_metadata, after_tp_metadata] =
      after_fp_future.Take();
  EXPECT_EQ(after_fp_metadata.last_generation_time, fp_generation_time);
  EXPECT_FALSE(after_fp_metadata.has_error);
  EXPECT_TRUE(after_tp_metadata.last_generation_time.is_null());
  EXPECT_FALSE(after_tp_metadata.has_error);
  ASSERT_EQ(after_fp.size(), 1u);
  EXPECT_EQ(after_fp[0].title, "Generated Todo");

#if !BUILDFLAG(IS_ANDROID)
  // 2. Generate Third-Party Auto Todos via ContextHubService.
  EXPECT_CALL(*mock_tab_provider_, GetTabs())
      .WillOnce(testing::Return(std::vector<content::WebContents*>{}));

  // Fast-forward mock time before 3P generation.
  task_environment_.FastForwardBy(base::Hours(2));
  base::Time tp_generation_time = base::Time::Now();

  base::test::TestFuture<bool> tp_gen_future;
  handler_->GenerateTabBasedTodos(tp_gen_future.GetCallback());
  EXPECT_TRUE(tp_gen_future.Get());

  // Verify GetAutoTodos returns both updated timestamps.
  base::test::TestFuture<const std::vector<context_hub::AutoTodoEntry>&,
                         const std::vector<context_hub::AutoTodoEntry>&,
                         const context_hub::AutoTodosGenerationMetadata&,
                         const context_hub::AutoTodosGenerationMetadata&>
      after_tp_future;
  handler_->GetAutoTodos(after_tp_future.GetCallback());
  auto [final_fp, final_tp, final_fp_metadata, final_tp_metadata] =
      after_tp_future.Take();
  EXPECT_EQ(final_fp_metadata.last_generation_time, fp_generation_time);
  EXPECT_FALSE(final_fp_metadata.has_error);
  EXPECT_EQ(final_tp_metadata.last_generation_time, tp_generation_time);
  EXPECT_FALSE(final_tp_metadata.has_error);
#endif
}

TEST_F(ContextHubPageHandlerTest, GetAutoTodos_ReturnsGenerationErrors) {
  // 1. Initial error states are false.
  base::test::TestFuture<const std::vector<context_hub::AutoTodoEntry>&,
                         const std::vector<context_hub::AutoTodoEntry>&,
                         const context_hub::AutoTodosGenerationMetadata&,
                         const context_hub::AutoTodosGenerationMetadata&>
      initial_future;
  handler_->GetAutoTodos(initial_future.GetCallback());
  auto [initial_fp, initial_tp, initial_fp_metadata, initial_tp_metadata] =
      initial_future.Take();
  EXPECT_FALSE(initial_fp_metadata.has_error);
  EXPECT_FALSE(initial_tp_metadata.has_error);

  // 2. Simulate 1P generation failure.
  personal_context::ContextMemoryError error =
      personal_context::ContextMemoryError::FromExecutionError(
          personal_context::ContextMemoryError::ExecutionError::
              kPermissionDenied);
  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::unexpected(error))));

  base::test::TestFuture<bool> fp_gen_future;
  handler_->GenerateFirstPartyAutoTodos(fp_gen_future.GetCallback());
  EXPECT_FALSE(fp_gen_future.Get());

  // Verify GetAutoTodos returns has_error = true.
  base::test::TestFuture<const std::vector<context_hub::AutoTodoEntry>&,
                         const std::vector<context_hub::AutoTodoEntry>&,
                         const context_hub::AutoTodosGenerationMetadata&,
                         const context_hub::AutoTodosGenerationMetadata&>
      error_future;
  handler_->GetAutoTodos(error_future.GetCallback());
  auto [err_fp, err_tp, err_fp_metadata, err_tp_metadata] = error_future.Take();
  EXPECT_TRUE(err_fp_metadata.has_error);
  EXPECT_FALSE(err_tp_metadata.has_error);

  // 3. Clear First Party Auto Todos should clear the error.
  base::test::TestFuture<bool> clear_future;
  handler_->ClearFirstPartyAutoTodos(clear_future.GetCallback());
  EXPECT_TRUE(clear_future.Get());

  base::test::TestFuture<const std::vector<context_hub::AutoTodoEntry>&,
                         const std::vector<context_hub::AutoTodoEntry>&,
                         const context_hub::AutoTodosGenerationMetadata&,
                         const context_hub::AutoTodosGenerationMetadata&>
      after_clear_future;
  handler_->GetAutoTodos(after_clear_future.GetCallback());
  auto [cleared_fp, cleared_tp, cleared_fp_metadata, cleared_tp_metadata] =
      after_clear_future.Take();
  EXPECT_FALSE(cleared_fp_metadata.has_error);
  EXPECT_FALSE(cleared_tp_metadata.has_error);

  // 4. Simulate failure again, then successful generation recovers the error
  // state.
  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::unexpected(error))));
  base::test::TestFuture<bool> fp_fail_future;
  handler_->GenerateFirstPartyAutoTodos(fp_fail_future.GetCallback());
  EXPECT_FALSE(fp_fail_future.Get());

  base::test::TestFuture<const std::vector<context_hub::AutoTodoEntry>&,
                         const std::vector<context_hub::AutoTodoEntry>&,
                         const context_hub::AutoTodosGenerationMetadata&,
                         const context_hub::AutoTodosGenerationMetadata&>
      error2_future;
  handler_->GetAutoTodos(error2_future.GetCallback());
  EXPECT_TRUE(std::get<2>(error2_future.Take()).has_error);

  personal_context::proto::AutoTodosResponse response;
  personal_context::proto::AutoTodoItem* todo = response.add_todos();
  todo->set_title("Recovered Todo");
  todo->set_description("Description");
  todo->set_actionable_url("https://example.com/action");
  todo->set_importance_score(0.85f);
  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));
  base::test::TestFuture<bool> fp_success_future;
  handler_->GenerateFirstPartyAutoTodos(fp_success_future.GetCallback());
  EXPECT_TRUE(fp_success_future.Get());

  base::test::TestFuture<const std::vector<context_hub::AutoTodoEntry>&,
                         const std::vector<context_hub::AutoTodoEntry>&,
                         const context_hub::AutoTodosGenerationMetadata&,
                         const context_hub::AutoTodosGenerationMetadata&>
      recovered_future;
  handler_->GetAutoTodos(recovered_future.GetCallback());
  auto [rec_fp, rec_tp, rec_fp_metadata, rec_tp_metadata] =
      recovered_future.Take();
  EXPECT_FALSE(rec_fp_metadata.has_error);
  EXPECT_FALSE(rec_tp_metadata.has_error);
}

TEST_F(ContextHubPageHandlerTest, UpdateAutoTodo_Success) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  AutoTodoEntry todo;
  todo.id = "todo_1";
  todo.title = "Updated Title";
  todo.description = "Updated Description";
  todo.importance_score = 0.75f;
  FirstPartyData fp_data;
  fp_data.actionable_url = GURL("https://example.com/start");
  fp_data.source_references = {GmailReference{
      GURL("https://mail.google.com/mail/u/0/#inbox/abc"), "ABC Subject"}};
  todo.data = std::move(fp_data);

  base::test::TestFuture<bool> replace_future;
  handler_->UpdateAutoTodo(std::move(todo), replace_future.GetCallback());
  EXPECT_TRUE(replace_future.Get());

  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service->GetAutoTodos(get_future.GetCallback());
  auto entries = get_future.Get();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].id, "todo_1");
  EXPECT_EQ(entries[0].title, "Updated Title");
  EXPECT_EQ(entries[0].description, "Updated Description");
  EXPECT_EQ(entries[0].importance_score, 0.75f);
  EXPECT_TRUE(entries[0].is_first_party());
  const auto& stored_fp_data = std::get<FirstPartyData>(entries[0].data);
  EXPECT_EQ(stored_fp_data.actionable_url, GURL("https://example.com/start"));
  ASSERT_EQ(stored_fp_data.source_references.size(), 1u);
  EXPECT_THAT(
      stored_fp_data.source_references[0],
      ::testing::VariantWith<GmailReference>(::testing::FieldsAre(
          GURL("https://mail.google.com/mail/u/0/#inbox/abc"), "ABC Subject")));
}

TEST_F(ContextHubPageHandlerTest, UpdateAutoTodo_ThirdParty_Success) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  AutoTodoEntry todo;
  todo.id = "tp_todo_1";
  todo.title = "Updated Tab Title";
  todo.description = "Updated Tab Description";
  todo.importance_score = 0.85f;
  ThirdPartyData tp_data;
  tp_data.tab_id = 999;
  tp_data.last_active_timestamp =
      base::Time::FromMillisecondsSinceUnixEpoch(1700000000000);
  tp_data.group_type = ThirdPartyData::GroupType::kUnfinishedAction;
  todo.data = std::move(tp_data);

  base::test::TestFuture<bool> replace_future;
  handler_->UpdateAutoTodo(std::move(todo), replace_future.GetCallback());
  EXPECT_TRUE(replace_future.Get());

  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service->GetAutoTodos(get_future.GetCallback());
  auto entries = get_future.Get();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].id, "tp_todo_1");
  EXPECT_EQ(entries[0].title, "Updated Tab Title");
  EXPECT_EQ(entries[0].description, "Updated Tab Description");
  EXPECT_EQ(entries[0].importance_score, 0.85f);
  EXPECT_TRUE(entries[0].is_third_party());
  EXPECT_EQ(entries[0].tab_id(), 999);
  EXPECT_EQ(entries[0].group_type(),
            ThirdPartyData::GroupType::kUnfinishedAction);
}

TEST_F(ContextHubPageHandlerTest, ClearFirstPartyAutoTodos) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  AutoTodoEntry fp_entry;
  fp_entry.id = "fp_1";
  fp_entry.title = "Workspace Todo";
  fp_entry.data = FirstPartyData{};

  AutoTodoEntry tp_entry;
  tp_entry.id = "tp_1";
  tp_entry.title = "Browser Todo";
  tp_entry.data = ThirdPartyData{.tab_id = 123};

  base::test::TestFuture<bool> add_future1, add_future2;
  service->UpdateAutoTodo(std::move(fp_entry), add_future1.GetCallback());
  EXPECT_TRUE(add_future1.Get());
  service->UpdateAutoTodo(std::move(tp_entry), add_future2.GetCallback());
  EXPECT_TRUE(add_future2.Get());

  base::test::TestFuture<bool> clear_future;
  handler_->ClearFirstPartyAutoTodos(clear_future.GetCallback());
  EXPECT_TRUE(clear_future.Get());

  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service->GetAutoTodos(get_future.GetCallback());
  auto entries = get_future.Get();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].id, "tp_1");
}

TEST_F(ContextHubPageHandlerTest, ClearThirdPartyAutoTodos) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  AutoTodoEntry fp_entry;
  fp_entry.id = "fp_1";
  fp_entry.title = "Workspace Todo";
  fp_entry.data = FirstPartyData{};

  AutoTodoEntry tp_entry;
  tp_entry.id = "tp_1";
  tp_entry.title = "Browser Todo";
  tp_entry.data = ThirdPartyData{.tab_id = 123};

  base::test::TestFuture<bool> add_future1, add_future2;
  service->UpdateAutoTodo(std::move(fp_entry), add_future1.GetCallback());
  EXPECT_TRUE(add_future1.Get());
  service->UpdateAutoTodo(std::move(tp_entry), add_future2.GetCallback());
  EXPECT_TRUE(add_future2.Get());

  base::test::TestFuture<bool> clear_future;
  handler_->ClearThirdPartyAutoTodos(clear_future.GetCallback());
  EXPECT_TRUE(clear_future.Get());

  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service->GetAutoTodos(get_future.GetCallback());
  auto entries = get_future.Get();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].id, "fp_1");
}

TEST_F(ContextHubPageHandlerTest, OnAutoTodosChanged) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  AutoTodoEntry entry;
  entry.id = "todo_1";
  entry.title = "Test Title";
  entry.description = "Test Description";
  entry.importance_score = 0.8f;

  base::test::TestFuture<std::vector<AutoTodoEntry>> future;
  EXPECT_CALL(mock_page_, OnAutoTodosChanged(_))
      .WillOnce([&future](const std::vector<AutoTodoEntry>& todos) {
        future.SetValue(todos);
      });

  service->UpdateAutoTodo(std::move(entry), base::DoNothing());

  auto todos = future.Take();
  ASSERT_EQ(todos.size(), 1u);
  EXPECT_EQ(todos[0].id, "todo_1");
  EXPECT_EQ(todos[0].title, "Test Title");
  EXPECT_EQ(todos[0].description, "Test Description");
  EXPECT_EQ(todos[0].importance_score, 0.8f);
}

TEST_F(ContextHubPageHandlerTest, GetAutoTodos_IncludesDismissedTodos) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  AutoTodoEntry active_entry;
  active_entry.id = "active_1";
  active_entry.status = AutoTodoEntry::Status::kActive;
  active_entry.data = FirstPartyData{
      .actionable_url = GURL("https://example.com/action"),
  };

  AutoTodoEntry dismissed_entry;
  dismissed_entry.id = "dismissed_1";
  dismissed_entry.status = AutoTodoEntry::Status::kDismissed;
  dismissed_entry.data = FirstPartyData{
      .actionable_url = GURL("https://example.com/action2"),
  };

  AutoTodoEntry completed_entry;
  completed_entry.id = "completed_1";
  completed_entry.status = AutoTodoEntry::Status::kCompleted;
  completed_entry.data = ThirdPartyData{
      .tab_id = 12345,
  };

  // Add Todos to the store.
  base::test::TestFuture<bool> active_future;
  service->UpdateAutoTodo(std::move(active_entry), active_future.GetCallback());
  ASSERT_TRUE(active_future.Get());

  base::test::TestFuture<bool> dismissed_future;
  service->UpdateAutoTodo(std::move(dismissed_entry),
                          dismissed_future.GetCallback());
  ASSERT_TRUE(dismissed_future.Get());

  base::test::TestFuture<bool> completed_future;
  service->UpdateAutoTodo(std::move(completed_entry),
                          completed_future.GetCallback());
  ASSERT_TRUE(completed_future.Get());

  // Verify that GetAutoTodos returns both active and dismissed todos to WebUI.
  base::test::TestFuture<const std::vector<context_hub::AutoTodoEntry>&,
                         const std::vector<context_hub::AutoTodoEntry>&,
                         const context_hub::AutoTodosGenerationMetadata&,
                         const context_hub::AutoTodosGenerationMetadata&>
      get_future;
  handler_->GetAutoTodos(get_future.GetCallback());

  auto [first_party, third_party, first_party_metadata, third_party_metadata] =
      get_future.Take();
  ASSERT_EQ(first_party.size(), 2u);
  std::vector<std::string> first_party_ids = {first_party.at(0).id,
                                              first_party.at(1).id};
  EXPECT_THAT(first_party_ids,
              testing::UnorderedElementsAre("active_1", "dismissed_1"));
  ASSERT_EQ(third_party.size(), 1u);
  EXPECT_EQ(third_party.at(0).id, "completed_1");
  EXPECT_TRUE(first_party_metadata.last_generation_time.is_null());
  EXPECT_FALSE(first_party_metadata.has_error);
  EXPECT_TRUE(third_party_metadata.last_generation_time.is_null());
  EXPECT_FALSE(third_party_metadata.has_error);

  // Verify that the dismissed item is still in the cache/store.
  base::test::TestFuture<std::vector<AutoTodoEntry>> service_get_future;
  service->GetAutoTodos(service_get_future.GetCallback());
  auto all_cached_entries = service_get_future.Get();
  EXPECT_EQ(all_cached_entries.size(), 3u);
}

TEST_F(ContextHubPageHandlerTest, OnAutoTodosChanged_IncludesDismissedTodos) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  // Updating the todo to dismissed should notify the page with the dismissed
  // todo.
  AutoTodoEntry dismissed_entry;
  dismissed_entry.id = "todo_1";
  dismissed_entry.status = AutoTodoEntry::Status::kDismissed;
  dismissed_entry.data = FirstPartyData{
      .actionable_url = GURL("https://example.com/action"),
  };

  base::test::TestFuture<std::vector<AutoTodoEntry>> dismissed_notify_future;
  EXPECT_CALL(mock_page_, OnAutoTodosChanged(_))
      .WillOnce([&dismissed_notify_future](
                    const std::vector<AutoTodoEntry>& updated_todos) {
        dismissed_notify_future.SetValue(updated_todos);
      });

  base::test::TestFuture<bool> replace_future;
  handler_->UpdateAutoTodo(std::move(dismissed_entry),
                           replace_future.GetCallback());
  EXPECT_TRUE(replace_future.Get());

  auto updated_todos = dismissed_notify_future.Take();
  ASSERT_EQ(updated_todos.size(), 1u);
  EXPECT_EQ(updated_todos[0].id, "todo_1");
  EXPECT_EQ(updated_todos[0].status, AutoTodoEntry::Status::kDismissed);

  // Verify that the dismissed item is in the cache.
  base::test::TestFuture<std::vector<AutoTodoEntry>> cache_future;
  service->GetAutoTodos(cache_future.GetCallback());
  auto cached_items = cache_future.Get();
  ASSERT_EQ(cached_items.size(), 1u);
  EXPECT_EQ(cached_items[0].id, "todo_1");
  EXPECT_EQ(cached_items[0].status, AutoTodoEntry::Status::kDismissed);
}

TEST_F(ContextHubPageHandlerTest, GetAutoTodos_IncludesChromeHistoryTodos) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  AutoTodoEntry gmail_entry;
  gmail_entry.id = "gmail_1";
  gmail_entry.title = "Gmail Todo";
  gmail_entry.data = FirstPartyData{
      .source_references = {GmailReference{
          GURL("https://mail.google.com/mail/u/0/#inbox/123"), "Subject"}},
      .actionable_url = GURL("https://example.com/action"),
  };

  AutoTodoEntry history_entry;
  history_entry.id = "history_1";
  history_entry.title = "History Todo";
  history_entry.data = FirstPartyData{
      .source_references = {ChromeHistoryEntry{
          GURL("https://example.com/history"), "History Title",
          base::Time::FromMillisecondsSinceUnixEpoch(1700000000000)}},
  };

  base::test::TestFuture<bool> gmail_future;
  service->UpdateAutoTodo(std::move(gmail_entry), gmail_future.GetCallback());
  ASSERT_TRUE(gmail_future.Get());

  base::test::TestFuture<bool> history_future;
  service->UpdateAutoTodo(std::move(history_entry),
                          history_future.GetCallback());
  ASSERT_TRUE(history_future.Get());

  // Verify that `GetAutoTodos()` returns both Gmail and Chrome history todos.
  base::test::TestFuture<const std::vector<context_hub::AutoTodoEntry>&,
                         const std::vector<context_hub::AutoTodoEntry>&,
                         const context_hub::AutoTodosGenerationMetadata&,
                         const context_hub::AutoTodosGenerationMetadata&>
      get_future;
  handler_->GetAutoTodos(get_future.GetCallback());

  auto [first_party, third_party, first_party_metadata, third_party_metadata] =
      get_future.Take();
  ASSERT_EQ(first_party.size(), 2u);
  std::vector<std::string> first_party_ids = {first_party.at(0).id,
                                              first_party.at(1).id};
  EXPECT_THAT(first_party_ids,
              testing::UnorderedElementsAre("gmail_1", "history_1"));
  EXPECT_TRUE(third_party.empty());
}

TEST_F(ContextHubPageHandlerTest,
       OnAutoTodosChanged_IncludesChromeHistoryTodos) {
  personal_context::proto::AutoTodosResponse response;

  personal_context::proto::AutoTodoItem* gmail_todo = response.add_todos();
  gmail_todo->set_title("Gmail Todo");
  gmail_todo->set_actionable_url("https://example.com/action");
  personal_context::proto::SourceReference* gmail_ref =
      gmail_todo->add_source_references();
  gmail_ref->mutable_gmail()->set_message_url(
      "https://mail.google.com/mail/u/0/#inbox/123");
  gmail_ref->mutable_gmail()->set_subject("Subject");

  personal_context::proto::AutoTodoItem* history_todo = response.add_todos();
  history_todo->set_title("History Todo");
  personal_context::proto::SourceReference* history_ref =
      history_todo->add_source_references();
  history_ref->mutable_chrome_history_entry()->set_url(
      "https://example.com/history");
  history_ref->mutable_chrome_history_entry()->set_title("History Page");
  history_ref->mutable_chrome_history_entry()
      ->mutable_visit_timestamp()
      ->set_seconds(1700000000);

  personal_context::proto::Any any_response;
  response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(personal_context::FetchContextResult(
          base::ok(std::move(any_response)))));

  EXPECT_CALL(mock_page_, OnFirstPartyAutoTodosGenerationStateChanged(true));
  EXPECT_CALL(mock_page_, OnAutoTodosChanged(Not(IsEmpty())))
      .WillOnce([](const std::vector<context_hub::AutoTodoEntry>& todos) {
        ASSERT_EQ(todos.size(), 2u);
        std::vector<std::string> titles = {todos[0].title, todos[1].title};
        EXPECT_THAT(titles, testing::UnorderedElementsAre("Gmail Todo",
                                                          "History Todo"));
      });
  EXPECT_CALL(mock_page_, OnFirstPartyAutoTodosGenerationStateChanged(false));

  base::test::TestFuture<bool> future;
  handler_->GenerateFirstPartyAutoTodos(future.GetCallback());
  EXPECT_TRUE(future.Get());
  mock_page_.Flush();
}

TEST_F(ContextHubPageHandlerTest, GetAllMemoryBankEntries_Empty) {
  base::test::TestFuture<const std::vector<MemoryBankEntry>&> future;
  handler_->GetAllMemoryBankEntries(future.GetCallback());

  std::vector<MemoryBankEntry> result = future.Take();
  EXPECT_TRUE(result.empty());
}

TEST_F(ContextHubPageHandlerTest, GetAllMemoryBankEntries_Success) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  base::test::TestFuture<bool> save_tab_future;
  service->SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, GURL("https://example.com/tab"),
                      "Tab Title", "Page text"),
      save_tab_future.GetCallback());
  ASSERT_TRUE(save_tab_future.Wait());

  base::test::TestFuture<bool> save_selection_future;
  service->SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTextSelection,
                      GURL("https://example.com/select"), "Selection Title",
                      "Selected Text Detail"),
      save_selection_future.GetCallback());
  ASSERT_TRUE(save_selection_future.Wait());

  base::test::TestFuture<bool> save_image_future;
  service->SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kImage, GURL("https://example.com/image"),
                      "Image Title", /*selected_text=*/std::nullopt,
                      GURL("https://example.com/photo.png")),
      save_image_future.GetCallback());
  ASSERT_TRUE(save_image_future.Wait());

  base::test::TestFuture<const std::vector<MemoryBankEntry>&> future;
  handler_->GetAllMemoryBankEntries(future.GetCallback());

  std::vector<MemoryBankEntry> result = future.Take();

  ASSERT_EQ(result.size(), 3u);

  const MemoryBankEntry* tab_entry = nullptr;
  const MemoryBankEntry* text_entry = nullptr;
  const MemoryBankEntry* image_entry = nullptr;
  for (const auto& entry : result) {
    if (entry.type == MemoryBankType::kTab) {
      tab_entry = &entry;
    } else if (entry.type == MemoryBankType::kTextSelection) {
      text_entry = &entry;
    } else if (entry.type == MemoryBankType::kImage) {
      image_entry = &entry;
    }
  }

  ASSERT_TRUE(tab_entry);
  EXPECT_EQ(tab_entry->url, GURL("https://example.com/tab"));
  EXPECT_EQ(tab_entry->tab_title, "Tab Title");
  EXPECT_FALSE(tab_entry->image_url.has_value());
  EXPECT_FALSE(tab_entry->timestamp.is_null());

  ASSERT_TRUE(text_entry);
  EXPECT_EQ(text_entry->url, GURL("https://example.com/select"));
  EXPECT_EQ(text_entry->tab_title, "Selection Title");
  EXPECT_EQ(text_entry->selected_text, "Selected Text Detail");
  EXPECT_FALSE(text_entry->image_url.has_value());
  EXPECT_FALSE(text_entry->timestamp.is_null());

  ASSERT_TRUE(image_entry);
  EXPECT_EQ(image_entry->url, GURL("https://example.com/image"));
  EXPECT_EQ(image_entry->tab_title, "Image Title");
  EXPECT_FALSE(image_entry->selected_text.has_value());
  EXPECT_EQ(image_entry->image_url, GURL("https://example.com/photo.png"));
  EXPECT_FALSE(image_entry->timestamp.is_null());
}

TEST_F(ContextHubPageHandlerTest, SearchMemoryBankEntries_Empty) {
  base::test::TestFuture<const std::vector<MemoryBankEntry>&> future;
  handler_->SearchMemoryBankEntries("query", future.GetCallback());

  std::vector<MemoryBankEntry> result = future.Take();
  EXPECT_TRUE(result.empty());
}

TEST_F(ContextHubPageHandlerTest, SearchMemoryBankEntries_Success) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  base::test::TestFuture<bool> save_selection_future;
  service->SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTextSelection,
                      GURL("https://example.com/select"), "Selection Title",
                      "Selected Text Detail"),
      save_selection_future.GetCallback());
  ASSERT_TRUE(save_selection_future.Wait());

  base::test::TestFuture<const std::vector<MemoryBankEntry>&> future;
  handler_->SearchMemoryBankEntries("Selected", future.GetCallback());

  std::vector<MemoryBankEntry> result = future.Take();
  ASSERT_EQ(result.size(), 1u);
  EXPECT_EQ(result[0].type, MemoryBankType::kTextSelection);
  EXPECT_EQ(result[0].url, GURL("https://example.com/select"));
  EXPECT_EQ(result[0].tab_title, "Selection Title");
  EXPECT_EQ(result[0].selected_text, "Selected Text Detail");
}

TEST_F(ContextHubPageHandlerTest, DeleteMemoryBankEntries_Success) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  base::test::TestFuture<bool> save_tab_future1;
  service->SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, GURL("https://example.com/tab1"),
                      "Tab Title 1", "Page text 1"),
      save_tab_future1.GetCallback());
  ASSERT_TRUE(save_tab_future1.Wait());

  base::test::TestFuture<bool> save_tab_future2;
  service->SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, GURL("https://example.com/tab2"),
                      "Tab Title 2", "Page text 2"),
      save_tab_future2.GetCallback());
  ASSERT_TRUE(save_tab_future2.Wait());

  base::test::TestFuture<const std::vector<MemoryBankEntry>&> get_all_future1;
  handler_->GetAllMemoryBankEntries(get_all_future1.GetCallback());
  std::vector<MemoryBankEntry> entries1 = get_all_future1.Take();
  ASSERT_EQ(entries1.size(), 2u);

  std::vector<int64_t> entry_ids = {entries1[0].id, entries1[1].id};
  base::test::TestFuture<void> delete_future;
  handler_->DeleteMemoryBankEntries(entry_ids, delete_future.GetCallback());
  ASSERT_TRUE(delete_future.Wait());

  base::test::TestFuture<const std::vector<MemoryBankEntry>&> get_all_future2;
  handler_->GetAllMemoryBankEntries(get_all_future2.GetCallback());
  std::vector<MemoryBankEntry> entries2 = get_all_future2.Take();
  EXPECT_TRUE(entries2.empty());
}

TEST_F(ContextHubPageHandlerTest, MemoryBankEntryDeltaNotifications) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  base::test::TestFuture<MemoryBankEntry> save_notify_future;
  EXPECT_CALL(mock_page_, OnMemoryBankEntryAdded(_))
      .WillOnce([&save_notify_future](const MemoryBankEntry& entry) {
        save_notify_future.SetValue(entry);
      });

  MemoryBankEntry entry(MemoryBankType::kTab, GURL("https://example.com/tab"),
                        "Tab Title", "Page text");
  entry.tags = {"tag1"};
  entry.note = "Note";
  entry.collection = "Collection";

  base::test::TestFuture<bool> save_future;
  service->SaveMemoryBankEntry(std::move(entry), save_future.GetCallback());
  EXPECT_TRUE(save_future.Get());

  MemoryBankEntry saved_entry = save_notify_future.Take();
  EXPECT_EQ(saved_entry.type, MemoryBankType::kTab);
  EXPECT_EQ(saved_entry.url, GURL("https://example.com/tab"));
  EXPECT_EQ(saved_entry.tab_title, "Tab Title");
  // Caller-provided text is ignored for tab entries saved without a source
  // WebContents.
  EXPECT_FALSE(saved_entry.selected_text.has_value());
  EXPECT_THAT(saved_entry.tags, testing::ElementsAre("tag1"));
  EXPECT_EQ(saved_entry.note, "Note");
  EXPECT_EQ(saved_entry.collection, "Collection");

  int64_t id = saved_entry.id;

  base::test::TestFuture<
      int64_t, browser::context_hub::mojom::MemoryBankEntryAnnotationsPtr>
      update_notify_future;
  EXPECT_CALL(mock_page_, OnMemoryBankEntryUpdated(_, _))
      .WillOnce([&update_notify_future](
                    int64_t updated_id,
                    browser::context_hub::mojom::MemoryBankEntryAnnotationsPtr
                        annotations) {
        update_notify_future.SetValue(updated_id, std::move(annotations));
      });

  auto annotations =
      browser::context_hub::mojom::MemoryBankEntryAnnotations::New();
  annotations->tags = std::vector<std::string>{"tag2"};
  annotations->note = "Updated Note";
  annotations->collection = "Updated Collection";

  base::test::TestFuture<bool> replace_future;
  handler_->UpdateMemoryBankEntryAnnotations(id, std::move(annotations),
                                             replace_future.GetCallback());
  EXPECT_TRUE(replace_future.Get());

  auto [updated_id, updated_annotations] = update_notify_future.Take();
  EXPECT_EQ(updated_id, id);
  ASSERT_TRUE(updated_annotations);
  ASSERT_TRUE(updated_annotations->tags.has_value());
  EXPECT_THAT(*updated_annotations->tags, testing::ElementsAre("tag2"));
  EXPECT_EQ(updated_annotations->note, "Updated Note");
  EXPECT_EQ(updated_annotations->collection, "Updated Collection");

  base::test::TestFuture<std::vector<int64_t>> delete_notify_future;
  EXPECT_CALL(mock_page_, OnMemoryBankEntriesDeleted(_))
      .WillOnce([&delete_notify_future](const std::vector<int64_t>& ids) {
        delete_notify_future.SetValue(ids);
      });

  base::test::TestFuture<void> delete_future;
  handler_->DeleteMemoryBankEntries({id}, delete_future.GetCallback());
  EXPECT_TRUE(delete_future.Wait());

  auto deleted_ids = delete_notify_future.Take();
  EXPECT_THAT(deleted_ids, testing::ElementsAre(id));
}

TEST_F(ContextHubPageHandlerTest, GetAllMemoryBankTags_Empty) {
  base::test::TestFuture<const std::vector<std::string>&> tags_future;
  handler_->GetAllMemoryBankTags(tags_future.GetCallback());
  EXPECT_TRUE(tags_future.Get().empty());
}

TEST_F(ContextHubPageHandlerTest, GetAllMemoryBankTags_Success) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  MemoryBankEntry entry1(MemoryBankType::kTab, GURL("https://example.com/tab1"),
                         "Tab Title 1", "Page text 1");
  entry1.tags = {"tag1", "tag2"};
  base::test::TestFuture<bool> save_tab_future1;
  service->SaveMemoryBankEntry(entry1, save_tab_future1.GetCallback());
  ASSERT_TRUE(save_tab_future1.Wait());

  MemoryBankEntry entry2(MemoryBankType::kTab, GURL("https://example.com/tab2"),
                         "Tab Title 2", "Page text 2");
  entry2.tags = {"tag2", "tag3"};
  base::test::TestFuture<bool> save_tab_future2;
  service->SaveMemoryBankEntry(entry2, save_tab_future2.GetCallback());
  ASSERT_TRUE(save_tab_future2.Wait());

  base::test::TestFuture<const std::vector<std::string>&> tags_future;
  handler_->GetAllMemoryBankTags(tags_future.GetCallback());
  EXPECT_THAT(tags_future.Get(),
              testing::UnorderedElementsAre("tag1", "tag2", "tag3"));
}

TEST_F(ContextHubPageHandlerTest, GetAllMemoryBankCollections_Empty) {
  base::test::TestFuture<const std::vector<std::string>&> coll_future;
  handler_->GetAllMemoryBankCollections(coll_future.GetCallback());
  EXPECT_TRUE(coll_future.Get().empty());
}

TEST_F(ContextHubPageHandlerTest, GetAllMemoryBankCollections_Success) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  MemoryBankEntry entry1(MemoryBankType::kTab, GURL("https://example.com/tab1"),
                         "Tab Title 1", "Page text 1");
  entry1.collection = "Research";
  base::test::TestFuture<bool> save_tab_future1;
  service->SaveMemoryBankEntry(entry1, save_tab_future1.GetCallback());
  ASSERT_TRUE(save_tab_future1.Wait());

  MemoryBankEntry entry2(MemoryBankType::kTab, GURL("https://example.com/tab2"),
                         "Tab Title 2", "Page text 2");
  entry2.collection = "Recipes";
  base::test::TestFuture<bool> save_tab_future2;
  service->SaveMemoryBankEntry(entry2, save_tab_future2.GetCallback());
  ASSERT_TRUE(save_tab_future2.Wait());

  base::test::TestFuture<const std::vector<std::string>&> coll_future;
  handler_->GetAllMemoryBankCollections(coll_future.GetCallback());
  EXPECT_THAT(coll_future.Get(), testing::ElementsAre("Recipes", "Research"));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextHubPageHandlerTest, SwitchToTab) {
  EXPECT_CALL(*mock_tab_provider_, SwitchToTab(42)).Times(1);

  handler_->SwitchToTab(42);
}

TEST_F(ContextHubPageHandlerTest, CloseTab) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  AutoTodoEntry entry;
  entry.id = "tp_1";
  entry.title = "Tab Todo";
  entry.status = AutoTodoEntry::Status::kActive;
  entry.data = ThirdPartyData{
      .tab_id = 42,
      .group_type = ThirdPartyData::GroupType::kNudgeToClose,
  };

  // Add the auto todo entry to cache.
  base::test::TestFuture<bool> bool_future;
  service->UpdateAutoTodo(std::move(entry), bool_future.GetCallback());
  ASSERT_TRUE(bool_future.Get());
  mock_page_.Flush();

  EXPECT_CALL(*mock_tab_provider_, CloseTab(42)).Times(1);

  base::test::TestFuture<std::vector<AutoTodoEntry>> notify_future;
  EXPECT_CALL(mock_page_, OnAutoTodosChanged(_))
      .WillOnce([&notify_future](const std::vector<AutoTodoEntry>& todos) {
        notify_future.SetValue(todos);
      });

  handler_->CloseTab(42);

  // Verify that the WebUI is notified with an empty list.
  auto updated_todos = notify_future.Take();
  EXPECT_TRUE(updated_todos.empty());

  base::test::TestFuture<std::vector<AutoTodoEntry>> get_future;
  service->GetAutoTodos(get_future.GetCallback());
  EXPECT_TRUE(get_future.Get().empty());
}

TEST_F(ContextHubPageHandlerTest, GetTabs_NoTabs) {
  EXPECT_CALL(*mock_tab_provider_, GetUngroupedTabs())
      .WillOnce(testing::Return(std::vector<content::WebContents*>{}));

  base::test::TestFuture<std::vector<browser::context_hub::mojom::TabInfoPtr>>
      future;
  handler_->GetTabs(future.GetCallback());

  std::vector<browser::context_hub::mojom::TabInfoPtr> tabs = future.Take();
  EXPECT_TRUE(tabs.empty());
}

TEST_F(ContextHubPageHandlerTest, GetTabs_WithTabs) {
  std::vector<std::unique_ptr<content::WebContents>> test_tabs;
  std::vector<content::WebContents*> raw_test_tabs;
  for (int i = 0; i < 3; ++i) {
    auto tab =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    sessions::SessionTabHelper::CreateForWebContents(
        tab.get(), sessions::SessionTabHelper::DelegateLookup());
    raw_test_tabs.push_back(tab.get());
    test_tabs.push_back(std::move(tab));
  }

  EXPECT_CALL(*mock_tab_provider_, GetUngroupedTabs())
      .WillOnce(testing::Return(raw_test_tabs));

  base::test::TestFuture<std::vector<browser::context_hub::mojom::TabInfoPtr>>
      future;
  handler_->GetTabs(future.GetCallback());

  std::vector<browser::context_hub::mojom::TabInfoPtr> tabs = future.Take();
  EXPECT_EQ(tabs.size(), 3u);
}

TEST_F(ContextHubPageHandlerTest, RetrieveAndGroupTabs_NoTabs) {
  EXPECT_CALL(*mock_tab_provider_, GetUngroupedTabs())
      .WillOnce(testing::Return(std::vector<content::WebContents*>{}));

  base::test::TestFuture<std::vector<browser::context_hub::mojom::TabGroupPtr>,
                         std::vector<browser::context_hub::mojom::TabInfoPtr>,
                         browser::context_hub::mojom::ChatMessagePtr>
      future;
  handler_->RetrieveAndGroupTabs(
      "",
      future.GetCallback<std::vector<browser::context_hub::mojom::TabGroupPtr>,
                         std::vector<browser::context_hub::mojom::TabInfoPtr>,
                         browser::context_hub::mojom::ChatMessagePtr>());

  auto [groups, ungrouped_tabs, llm_response] = future.Take();
  EXPECT_TRUE(groups.empty());
  EXPECT_TRUE(ungrouped_tabs.empty());
  EXPECT_FALSE(llm_response);
}

TEST_F(ContextHubPageHandlerTest, RetrieveAndGroupTabs_WithTabs) {
  std::vector<std::unique_ptr<content::WebContents>> test_tabs;
  std::vector<content::WebContents*> raw_test_tabs;
  std::vector<int64_t> tab_ids;
  for (int i = 0; i < 5; ++i) {
    auto tab =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    sessions::SessionTabHelper::CreateForWebContents(
        tab.get(), sessions::SessionTabHelper::DelegateLookup());
    tab_ids.push_back(sessions::SessionTabHelper::IdForTab(tab.get()).id());
    raw_test_tabs.push_back(tab.get());
    test_tabs.push_back(std::move(tab));
  }

  EXPECT_CALL(*mock_tab_provider_, GetUngroupedTabs())
      .WillOnce(testing::Return(raw_test_tabs));

  EXPECT_CALL(
      *GetMockOptimizationGuideService(),
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kContextHub, _,
                   _, _))
      .WillOnce([tab_ids](
                    optimization_guide::ModelBasedCapabilityKey feature,
                    const google::protobuf::MessageLite& request_metadata,
                    const optimization_guide::ModelExecutionOptions& options,
                    optimization_guide::
                        OptimizationGuideModelExecutionResultCallback
                            callback) {
        const auto& request =
            static_cast<const optimization_guide::proto::ContextHubRequest&>(
                request_metadata);
        EXPECT_EQ(request.user_command(), "test command");

        optimization_guide::proto::ContextHubResponse response;
        optimization_guide::proto::GroupResponse* group_response =
            response.mutable_group_response();
        group_response->set_text_response("Here are your organized tabs.");
        optimization_guide::proto::TabGroupMinimal* group1 =
            group_response->add_minimal_tab_groups();
        group1->set_label("Group 1");
        group1->add_tab_ids(tab_ids[0]);
        group1->add_tab_ids(tab_ids[1]);

        optimization_guide::proto::TabGroupMinimal* group2 =
            group_response->add_minimal_tab_groups();
        group2->set_label("Group 2");
        group2->add_tab_ids(tab_ids[2]);
        group2->add_tab_ids(tab_ids[3]);

        optimization_guide::proto::Any any_response;
        any_response.set_type_url(
            "type.googleapis.com/optimization_guide.proto.ContextHubResponse");
        response.SerializeToString(any_response.mutable_value());

        std::move(callback).Run(
            optimization_guide::OptimizationGuideModelExecutionResult(
                base::ok(std::move(any_response)), nullptr),
            nullptr);
      });

  base::test::TestFuture<std::vector<browser::context_hub::mojom::TabGroupPtr>,
                         std::vector<browser::context_hub::mojom::TabInfoPtr>,
                         browser::context_hub::mojom::ChatMessagePtr>
      future;
  handler_->RetrieveAndGroupTabs(
      "test command",
      future.GetCallback<std::vector<browser::context_hub::mojom::TabGroupPtr>,
                         std::vector<browser::context_hub::mojom::TabInfoPtr>,
                         browser::context_hub::mojom::ChatMessagePtr>());

  auto [groups, ungrouped_tabs, llm_response] = future.Take();
  EXPECT_EQ(groups.size(), 2u);
  size_t total_tabs = ungrouped_tabs.size();
  for (const auto& group : groups) {
    total_tabs += group->tabs.size();
    EXPECT_GE(group->tabs.size(), 2u);
  }
  EXPECT_EQ(total_tabs, 5u);
  ASSERT_TRUE(llm_response);
  EXPECT_EQ(llm_response->role,
            browser::context_hub::mojom::ChatRole::kAssistant);
  EXPECT_EQ(llm_response->content, "Here are your organized tabs.");
}

TEST_F(ContextHubPageHandlerTest, GetExistingTabGroupsAndChats_WithGroups) {
  std::vector<std::unique_ptr<content::WebContents>> test_tabs;
  std::vector<content::WebContents*> raw_test_tabs;
  std::vector<int32_t> tab_ids;
  for (int i = 0; i < 3; ++i) {
    auto tab =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    sessions::SessionTabHelper::CreateForWebContents(
        tab.get(), sessions::SessionTabHelper::DelegateLookup());
    tab_ids.push_back(sessions::SessionTabHelper::IdForTab(tab.get()).id());
    raw_test_tabs.push_back(tab.get());
    test_tabs.push_back(std::move(tab));
  }

  // 1. Group tabs so that service stores tab groups.
  EXPECT_CALL(*mock_tab_provider_, GetUngroupedTabs())
      .WillOnce(testing::Return(raw_test_tabs));

  EXPECT_CALL(
      *GetMockOptimizationGuideService(),
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kContextHub, _,
                   _, _))
      .WillOnce([tab_ids](
                    optimization_guide::ModelBasedCapabilityKey feature,
                    const google::protobuf::MessageLite& request_metadata,
                    const optimization_guide::ModelExecutionOptions& options,
                    optimization_guide::
                        OptimizationGuideModelExecutionResultCallback
                            callback) {
        optimization_guide::proto::ContextHubResponse response;
        optimization_guide::proto::GroupResponse* group_response =
            response.mutable_group_response();
        optimization_guide::proto::TabGroupMinimal* group1 =
            group_response->add_minimal_tab_groups();
        group1->set_label("Existing Group");
        group1->add_tab_ids(tab_ids[0]);
        group1->add_tab_ids(tab_ids[1]);

        optimization_guide::proto::Any any_response;
        any_response.set_type_url(
            "type.googleapis.com/optimization_guide.proto.ContextHubResponse");
        response.SerializeToString(any_response.mutable_value());

        std::move(callback).Run(
            optimization_guide::OptimizationGuideModelExecutionResult(
                base::ok(std::move(any_response)), nullptr),
            nullptr);
      });

  base::test::TestFuture<std::vector<browser::context_hub::mojom::TabGroupPtr>,
                         std::vector<browser::context_hub::mojom::TabInfoPtr>,
                         browser::context_hub::mojom::ChatMessagePtr>
      group_future;
  handler_->RetrieveAndGroupTabs(
      "",
      group_future
          .GetCallback<std::vector<browser::context_hub::mojom::TabGroupPtr>,
                       std::vector<browser::context_hub::mojom::TabInfoPtr>,
                       browser::context_hub::mojom::ChatMessagePtr>());
  EXPECT_TRUE(group_future.Wait());

  // 2. Add chat history turn.
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  service->AddTabGroupChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_USER, "Hello");

  // 3. Call GetExistingTabGroupsAndChats and verify output.
  EXPECT_CALL(*mock_tab_provider_, GetUngroupedTabs())
      .WillOnce(testing::Return(raw_test_tabs));

  base::test::TestFuture<
      std::vector<browser::context_hub::mojom::TabGroupPtr>,
      std::vector<browser::context_hub::mojom::TabInfoPtr>,
      std::vector<browser::context_hub::mojom::ChatMessagePtr>>
      existing_future;
  handler_->GetExistingTabGroupsAndChats(
      existing_future.GetCallback<
          std::vector<browser::context_hub::mojom::TabGroupPtr>,
          std::vector<browser::context_hub::mojom::TabInfoPtr>,
          std::vector<browser::context_hub::mojom::ChatMessagePtr>>());

  auto [groups, ungrouped_tabs, chat_history] = existing_future.Take();
  ASSERT_EQ(groups.size(), 1u);
  EXPECT_EQ(groups[0]->label, "Existing Group");
  EXPECT_EQ(groups[0]->tabs.size(), 2u);

  ASSERT_EQ(ungrouped_tabs.size(), 1u);
  EXPECT_EQ(ungrouped_tabs[0]->id, tab_ids[2]);

  ASSERT_EQ(chat_history.size(), 1u);
  EXPECT_EQ(chat_history[0]->content, "Hello");
  EXPECT_EQ(chat_history[0]->role,
            browser::context_hub::mojom::ChatRole::kUser);
}

TEST_F(ContextHubPageHandlerTest, GetExistingTabGroupsAndChats_NoGroups) {
  EXPECT_CALL(*mock_tab_provider_, GetUngroupedTabs())
      .WillOnce(testing::Return(std::vector<content::WebContents*>{}));

  base::test::TestFuture<
      std::vector<browser::context_hub::mojom::TabGroupPtr>,
      std::vector<browser::context_hub::mojom::TabInfoPtr>,
      std::vector<browser::context_hub::mojom::ChatMessagePtr>>
      future;
  handler_->GetExistingTabGroupsAndChats(
      future.GetCallback<
          std::vector<browser::context_hub::mojom::TabGroupPtr>,
          std::vector<browser::context_hub::mojom::TabInfoPtr>,
          std::vector<browser::context_hub::mojom::ChatMessagePtr>>());

  auto [groups, ungrouped_tabs, chat_history] = future.Take();
  EXPECT_TRUE(groups.empty());
  EXPECT_TRUE(ungrouped_tabs.empty());
  EXPECT_TRUE(chat_history.empty());
}

TEST_F(ContextHubPageHandlerTest, ReplaceTabGroups_ReplacesStoredGroups) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  TabGroupEntry old_group;
  old_group.label = "Old";
  old_group.tab_ids = {1, 2};
  base::test::TestFuture<void> seed_future;
  service->ReplaceTabGroups({old_group}, seed_future.GetCallback());
  ASSERT_TRUE(seed_future.Wait());

  std::vector<browser::context_hub::mojom::TabGroupPtr> groups;
  groups.push_back(browser::context_hub::mojom::TabGroup::New());
  groups.back()->label = "A";
  groups.back()->tabs.push_back(browser::context_hub::mojom::TabInfo::New(
      3, "Tab 3", GURL("https://example3.com")));
  groups.back()->tabs.push_back(browser::context_hub::mojom::TabInfo::New(
      4, "Tab 4", GURL("https://example4.com")));
  groups.push_back(browser::context_hub::mojom::TabGroup::New());
  groups.back()->label = "B";
  groups.back()->tabs.push_back(browser::context_hub::mojom::TabInfo::New(
      5, "Tab 5", GURL("https://example5.com")));

  base::test::TestFuture<void> replace_future;
  handler_->ReplaceTabGroups(std::move(groups), replace_future.GetCallback());
  ASSERT_TRUE(replace_future.Wait());

  base::test::TestFuture<std::vector<TabGroupEntry>> stored_future;
  service->GetTabGroups(stored_future.GetCallback());
  EXPECT_THAT(
      stored_future.Get(),
      ElementsAre(
          AllOf(Field(&TabGroupEntry::label, "A"),
                Field(&TabGroupEntry::tab_ids, ElementsAre(3, 4)),
                Field(&TabGroupEntry::tabs,
                      ElementsAre(
                          FieldsAre(3, "Tab 3", GURL("https://example3.com"), _,
                                    _),
                          FieldsAre(4, "Tab 4", GURL("https://example4.com"), _,
                                    _)))),
          AllOf(Field(&TabGroupEntry::label, "B"),
                Field(&TabGroupEntry::tab_ids, ElementsAre(5)))));
}

TEST_F(ContextHubPageHandlerTest, ReplaceTabGroups_DropsEmptyGroups) {
  std::vector<browser::context_hub::mojom::TabGroupPtr> groups;
  groups.push_back(browser::context_hub::mojom::TabGroup::New());
  groups.back()->label = "Empty";
  groups.push_back(browser::context_hub::mojom::TabGroup::New());
  groups.back()->label = "Kept";
  groups.back()->tabs.push_back(browser::context_hub::mojom::TabInfo::New(
      1, "Tab 1", GURL("https://example1.com")));

  base::test::TestFuture<void> replace_future;
  handler_->ReplaceTabGroups(std::move(groups), replace_future.GetCallback());
  ASSERT_TRUE(replace_future.Wait());

  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  base::test::TestFuture<std::vector<TabGroupEntry>> stored_future;
  service->GetTabGroups(stored_future.GetCallback());
  EXPECT_THAT(stored_future.Get(),
              ElementsAre(Field(&TabGroupEntry::label, "Kept")));
}

TEST_F(ContextHubPageHandlerTest, ReplaceTabGroups_EmptyClearsStore) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  TabGroupEntry group;
  group.label = "Group";
  group.tab_ids = {1, 2};
  base::test::TestFuture<void> seed_future;
  service->ReplaceTabGroups({group}, seed_future.GetCallback());
  ASSERT_TRUE(seed_future.Wait());

  base::test::TestFuture<void> replace_future;
  handler_->ReplaceTabGroups({}, replace_future.GetCallback());
  ASSERT_TRUE(replace_future.Wait());

  base::test::TestFuture<std::vector<TabGroupEntry>> stored_future;
  service->GetTabGroups(stored_future.GetCallback());
  EXPECT_THAT(stored_future.Get(), IsEmpty());
}

TEST_F(ContextHubPageHandlerTest, GenerateTabBasedTodos) {
  std::vector<std::unique_ptr<content::WebContents>> test_tabs;
  std::vector<content::WebContents*> raw_test_tabs;
  auto tab =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  sessions::SessionTabHelper::CreateForWebContents(
      tab.get(), sessions::SessionTabHelper::DelegateLookup());
  raw_test_tabs.push_back(tab.get());
  test_tabs.push_back(std::move(tab));

  EXPECT_CALL(*mock_tab_provider_, GetTabs())
      .WillOnce(testing::Return(raw_test_tabs));

  EXPECT_CALL(mock_page_, OnAutoTodosChanged(_)).Times(0);
  EXPECT_CALL(mock_page_, OnThirdPartyAutoTodosGenerationStateChanged(_))
      .Times(0);

  base::test::TestFuture<bool> future;
  handler_->GenerateTabBasedTodos(future.GetCallback());
  EXPECT_TRUE(future.Get());
}
#endif

TEST_F(ContextHubPageHandlerTest, ClearTabGroupChatHistory) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  service->AddTabGroupChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_USER, "Message");
  EXPECT_EQ(service->GetTabGroupChatHistory().size(), 1u);

  base::test::TestFuture<void> future;
  handler_->ClearTabGroupChatHistory(future.GetCallback());
  EXPECT_TRUE(future.Wait());

  EXPECT_TRUE(service->GetTabGroupChatHistory().empty());
}

TEST_F(ContextHubPageHandlerTest, AutoTabGroupsPreferences_GetReturnsDefaults) {
  base::test::TestFuture<const std::string&> future;
  handler_->GetAutoTabGroupsPreferences(future.GetCallback());
  // Nothing is stored yet, so the effective document is the defaults.
  EXPECT_FALSE(future.Get().empty());
  EXPECT_NE(future.Get().find("Group tabs by task"), std::string::npos);
}

TEST_F(ContextHubPageHandlerTest, AutoTabGroupsPreferences_SetNotifiesAndGets) {
  std::string pushed;
  // A save through the page handler is a user change.
  EXPECT_CALL(
      mock_page_,
      OnAutoTabGroupsPreferencesChanged(
          _, browser::context_hub::mojom::PreferencesChangeSource::kUser))
      .WillOnce(
          [&pushed](const std::string& text,
                    browser::context_hub::mojom::PreferencesChangeSource) {
            pushed = text;
          });

  base::test::TestFuture<bool> set_future;
  handler_->SetAutoTabGroupsPreferences("- Keep work tabs together.",
                                        set_future.GetCallback());
  EXPECT_TRUE(set_future.Get());
  mock_page_.Flush();
  EXPECT_EQ(pushed, "- Keep work tabs together.");

  base::test::TestFuture<const std::string&> get_future;
  handler_->GetAutoTabGroupsPreferences(get_future.GetCallback());
  EXPECT_EQ(get_future.Get(), "- Keep work tabs together.");
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextHubPageHandlerTest,
       AutoTabGroupsPreferences_RefinementSourceIsForwarded) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  // A session: one suggested group and a follow-up prompt from the user.
  context_hub::TabGroupEntry group{
      .label = "Work",
      .tab_ids = {1, 2},
  };
  base::test::TestFuture<void> replace_future;
  service->ReplaceTabGroups({group}, replace_future.GetCallback());
  ASSERT_TRUE(replace_future.Wait());
  service->AddTabGroupChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_USER,
      "keep work and personal separate");

  EXPECT_CALL(*mock_tab_provider_, ConfirmTabGroups(_))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(
      *GetMockOptimizationGuideService(),
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kContextHub, _,
                   _, _))
      .WillOnce(
          [](optimization_guide::ModelBasedCapabilityKey feature,
             const google::protobuf::MessageLite& request_metadata,
             const optimization_guide::ModelExecutionOptions& options,
             optimization_guide::OptimizationGuideModelExecutionResultCallback
                 callback) {
            optimization_guide::proto::ContextHubResponse response;
            response.mutable_auto_tab_groups_preference_refinement_response()
                ->set_preferences("- Refined.");
            optimization_guide::proto::Any any_response;
            any_response.set_type_url(
                "type.googleapis.com/"
                "optimization_guide.proto.ContextHubResponse");
            response.SerializeToString(any_response.mutable_value());
            std::move(callback).Run(
                optimization_guide::OptimizationGuideModelExecutionResult(
                    base::ok(std::move(any_response)), nullptr),
                nullptr);
          });

  // The handler forwards the service's change source via `service_observation_`
  // so the page can tell a model refinement apart from the user's own saves.
  EXPECT_CALL(
      mock_page_,
      OnAutoTabGroupsPreferencesChanged(
          "- Refined.",
          browser::context_hub::mojom::PreferencesChangeSource::kRefinement));
  base::test::TestFuture<bool> confirm_future;
  handler_->ConfirmAllTabGroups(confirm_future.GetCallback());
  EXPECT_TRUE(confirm_future.Get());
  mock_page_.Flush();
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ContextHubPageHandlerTest, AutoTabGroupsPreferences_SetEmptyResets) {
  base::test::TestFuture<bool> set_future;
  handler_->SetAutoTabGroupsPreferences("- Keep work tabs together.",
                                        set_future.GetCallback());
  ASSERT_TRUE(set_future.Get());

  base::test::TestFuture<bool> reset_future;
  handler_->SetAutoTabGroupsPreferences("", reset_future.GetCallback());
  EXPECT_TRUE(reset_future.Get());

  base::test::TestFuture<const std::string&> get_future;
  handler_->GetAutoTabGroupsPreferences(get_future.GetCallback());
  EXPECT_NE(get_future.Get().find("Group tabs by task"), std::string::npos);
}

TEST_F(ContextHubPageHandlerTest,
       AutoTabGroupsPreferences_TooLong_ReportsBadMessage) {
  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;
  handler_->SetAutoTabGroupsPreferences(
      std::string(
          browser::context_hub::mojom::kMaxAutoTabGroupsPreferencesLength + 1,
          'a'),
      base::DoNothing());
  EXPECT_EQ("Invalid AutoTabGroups preferences",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(ContextHubPageHandlerTest,
       AutoTabGroupsPreferences_InvalidUtf8_ReportsBadMessage) {
  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;
  handler_->SetAutoTabGroupsPreferences("\xff\xfe", base::DoNothing());
  EXPECT_EQ("Invalid AutoTabGroups preferences",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(ContextHubPageHandlerTest, GetAndClearMemoryBankChatHistory) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  service->AddMemoryBankChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_USER, "User query");
  task_environment_.FastForwardBy(base::Milliseconds(1));
  service->AddMemoryBankChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT,
      "Assistant response",
      {{.title = "Ref Title", .url = GURL("https://example.com/ref")}});

  base::test::TestFuture<const std::vector<MemoryBankChatHistoryTurn>&>
      get_future;
  handler_->GetMemoryBankChatHistory(get_future.GetCallback());
  std::vector<MemoryBankChatHistoryTurn> history = get_future.Take();
  ASSERT_EQ(history.size(), 2u);
  EXPECT_EQ(history[0].turn.role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_USER);
  EXPECT_EQ(history[0].turn.message_content(), "User query");
  EXPECT_TRUE(history[0].citations.empty());
  EXPECT_EQ(history[1].turn.role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  EXPECT_EQ(history[1].turn.message_content(), "Assistant response");
  ASSERT_EQ(history[1].citations.size(), 1u);
  EXPECT_EQ(history[1].citations[0].title, "Ref Title");
  EXPECT_EQ(history[1].citations[0].url, GURL("https://example.com/ref"));

  base::test::TestFuture<void> clear_future;
  handler_->ClearMemoryBankChatHistory(clear_future.GetCallback());
  EXPECT_TRUE(clear_future.Wait());
  EXPECT_TRUE(service->GetMemoryBankChatHistory().empty());
}

TEST_F(ContextHubPageHandlerTest, ClearTabGroups) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  base::test::TestFuture<void> future;
  handler_->ClearTabGroups(future.GetCallback());
  EXPECT_TRUE(future.Wait());

  base::test::TestFuture<std::vector<TabGroupEntry>> stored_groups_future;
  service->GetTabGroups(stored_groups_future.GetCallback());
  EXPECT_TRUE(stored_groups_future.Get().empty());
}

TEST_F(ContextHubPageHandlerTest, AskGeminiWithContext_Success) {
  EXPECT_CALL(
      *GetMockOptimizationGuideService(),
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kContextHub, _,
                   _, _))
      .WillOnce([](optimization_guide::ModelBasedCapabilityKey feature,
                   const google::protobuf::MessageLite& request_metadata,
                   const optimization_guide::ModelExecutionOptions& options,
                   optimization_guide::
                       OptimizationGuideModelExecutionResultCallback callback) {
        const auto& request =
            static_cast<const optimization_guide::proto::ContextHubRequest&>(
                request_metadata);
        EXPECT_EQ(request.request_type(),
                  optimization_guide::proto::
                      CONTEXT_HUB_REQUEST_TYPE_MEMORY_BANK_CHAT);
        EXPECT_EQ(request.user_command(), "Summarize memories");

        optimization_guide::proto::ContextHubResponse response;
        response.mutable_memory_bank_chat_response()->set_text_response(
            "Gemini response for prompt.");

        optimization_guide::proto::Any any_response;
        any_response.set_type_url(
            "type.googleapis.com/optimization_guide.proto.ContextHubResponse");
        response.SerializeToString(any_response.mutable_value());

        std::move(callback).Run(
            optimization_guide::OptimizationGuideModelExecutionResult(
                base::ok(std::move(any_response)), nullptr),
            nullptr);
      });

  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  base::test::TestFuture<const MemoryBankChatHistoryTurn&> future;
  handler_->AskGeminiWithContext("Summarize memories", {1, 2},
                                 /*save_to_history=*/true,
                                 future.GetCallback());

  MemoryBankChatHistoryTurn response = future.Take();
  EXPECT_EQ(response.turn.role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  EXPECT_EQ(response.turn.message_content(), "Gemini response for prompt.");
  EXPECT_TRUE(response.citations.empty());
  EXPECT_EQ(service->GetMemoryBankChatHistory().size(), 2u);
}

TEST_F(ContextHubPageHandlerTest, AskGeminiWithContext_WithSelectedEntries) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  base::test::TestFuture<bool> save_future;
  service->SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kTab, GURL("https://example.com/test"),
                      "Test Page", "Page content"),
      save_future.GetCallback());
  ASSERT_TRUE(save_future.Wait());

  base::test::TestFuture<const std::vector<MemoryBankEntry>&>
      all_entries_future;
  handler_->GetAllMemoryBankEntries(all_entries_future.GetCallback());
  auto entries = all_entries_future.Take();
  ASSERT_EQ(entries.size(), 1u);
  int64_t entry_id = entries[0].id;

  EXPECT_CALL(
      *GetMockOptimizationGuideService(),
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kContextHub, _,
                   _, _))
      .WillOnce([entry_id](
                    optimization_guide::ModelBasedCapabilityKey feature,
                    const google::protobuf::MessageLite& request_metadata,
                    const optimization_guide::ModelExecutionOptions& options,
                    optimization_guide::
                        OptimizationGuideModelExecutionResultCallback
                            callback) {
        const auto& request =
            static_cast<const optimization_guide::proto::ContextHubRequest&>(
                request_metadata);
        EXPECT_EQ(request.request_type(),
                  optimization_guide::proto::
                      CONTEXT_HUB_REQUEST_TYPE_MEMORY_BANK_CHAT);
        EXPECT_EQ(request.user_command(), "Summarize");
        ASSERT_EQ(request.entry_items_size(), 1);
        EXPECT_TRUE(request.entry_items(0).has_memory_bank_entry());
        EXPECT_EQ(request.entry_items(0).memory_bank_entry().id(), entry_id);
        EXPECT_EQ(request.entry_items(0).memory_bank_entry().tab_title(),
                  "Test Page");
        EXPECT_EQ(request.entry_items(0).memory_bank_entry().url(),
                  "https://example.com/test");

        optimization_guide::proto::ContextHubResponse response;
        auto* chat_response = response.mutable_memory_bank_chat_response();
        chat_response->set_text_response("Summary of Test Page.");
        chat_response->add_cited_entry_indices(0);

        optimization_guide::proto::Any any_response;
        any_response.set_type_url(
            "type.googleapis.com/optimization_guide.proto.ContextHubResponse");
        response.SerializeToString(any_response.mutable_value());

        std::move(callback).Run(
            optimization_guide::OptimizationGuideModelExecutionResult(
                base::ok(std::move(any_response)), nullptr),
            nullptr);
      });

  base::test::TestFuture<const MemoryBankChatHistoryTurn&> ask_future;
  handler_->AskGeminiWithContext("Summarize", {entry_id},
                                 /*save_to_history=*/false,
                                 ask_future.GetCallback());

  MemoryBankChatHistoryTurn response = ask_future.Take();
  EXPECT_EQ(response.turn.role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  EXPECT_EQ(response.turn.message_content(), "Summary of Test Page.");
  ASSERT_EQ(response.citations.size(), 1u);
  EXPECT_EQ(response.citations[0].title, "Test Page");
  EXPECT_EQ(response.citations[0].url, GURL("https://example.com/test"));
  EXPECT_TRUE(service->GetMemoryBankChatHistory().empty());
}

TEST_F(ContextHubPageHandlerTest, AskGeminiWithContext_WithImageEntry) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  base::test::TestFuture<bool> save_image_future;
  service->SaveMemoryBankEntry(
      MemoryBankEntry(MemoryBankType::kImage, GURL("https://example.com/test"),
                      "Test Diagram", /*selected_text=*/std::nullopt,
                      GURL("https://example.com/diagram.png")),
      save_image_future.GetCallback());
  ASSERT_TRUE(save_image_future.Wait());

  base::test::TestFuture<const std::vector<MemoryBankEntry>&>
      all_entries_future;
  handler_->GetAllMemoryBankEntries(all_entries_future.GetCallback());
  std::vector<MemoryBankEntry> entries = all_entries_future.Take();
  ASSERT_EQ(entries.size(), 1u);
  int64_t entry_id = entries[0].id;

  EXPECT_CALL(
      *GetMockOptimizationGuideService(),
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kContextHub, _,
                   _, _))
      .WillOnce([entry_id](
                    optimization_guide::ModelBasedCapabilityKey feature,
                    const google::protobuf::MessageLite& request_metadata,
                    const optimization_guide::ModelExecutionOptions& options,
                    optimization_guide::
                        OptimizationGuideModelExecutionResultCallback
                            callback) {
        const auto& request =
            static_cast<const optimization_guide::proto::ContextHubRequest&>(
                request_metadata);
        EXPECT_EQ(request.request_type(),
                  optimization_guide::proto::
                      CONTEXT_HUB_REQUEST_TYPE_MEMORY_BANK_CHAT);
        EXPECT_EQ(request.user_command(), "Describe diagram");
        ASSERT_EQ(request.entry_items_size(), 1);
        EXPECT_TRUE(request.entry_items(0).has_memory_bank_entry());
        EXPECT_EQ(request.entry_items(0).memory_bank_entry().id(), entry_id);
        EXPECT_EQ(request.entry_items(0).memory_bank_entry().tab_title(),
                  "Test Diagram");
        EXPECT_EQ(request.entry_items(0).memory_bank_entry().url(),
                  "https://example.com/test");
        EXPECT_EQ(request.entry_items(0).memory_bank_entry().type(),
                  optimization_guide::proto::MEMORY_BANK_TYPE_IMAGE);

        optimization_guide::proto::ContextHubResponse response;
        optimization_guide::proto::MemoryBankChatResponse* chat_response =
            response.mutable_memory_bank_chat_response();
        chat_response->set_text_response("Description of Test Diagram.");
        chat_response->add_cited_entry_indices(0);

        optimization_guide::proto::Any any_response;
        any_response.set_type_url(
            "type.googleapis.com/optimization_guide.proto.ContextHubResponse");
        response.SerializeToString(any_response.mutable_value());

        std::move(callback).Run(
            optimization_guide::OptimizationGuideModelExecutionResult(
                base::ok(std::move(any_response)), nullptr),
            nullptr);
      });

  base::test::TestFuture<const MemoryBankChatHistoryTurn&> ask_future;
  handler_->AskGeminiWithContext("Describe diagram", {entry_id},
                                 /*save_to_history=*/false,
                                 ask_future.GetCallback());

  MemoryBankChatHistoryTurn response = ask_future.Take();
  EXPECT_EQ(response.turn.role(),
            optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT);
  EXPECT_EQ(response.turn.message_content(), "Description of Test Diagram.");
  ASSERT_EQ(response.citations.size(), 1u);
  EXPECT_EQ(response.citations[0].title, "Test Diagram");
  EXPECT_EQ(response.citations[0].url, GURL("https://example.com/test"));
  EXPECT_EQ(response.citations[0].image_url,
            GURL("https://example.com/diagram.png"));
  EXPECT_TRUE(service->GetMemoryBankChatHistory().empty());
}

TEST_F(ContextHubPageHandlerTest, ClearTodoFeedbacks) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  // Add a feedback item.
  auto feedback = browser::context_hub::mojom::AutoTodoItemFeedback::New();
  feedback->todo_id = "todo_1";
  feedback->liked = true;

  base::test::TestFuture<void> set_future;
  handler_->SetTodoFeedback(std::move(feedback), set_future.GetCallback());
  EXPECT_TRUE(set_future.Wait());
  // Verify that the feedback item was added.
  EXPECT_EQ(1u, service->GetTodoFeedbacks().size());

  base::test::TestFuture<void> clear_future;
  handler_->ClearTodoFeedbacks(clear_future.GetCallback());
  EXPECT_TRUE(clear_future.Wait());
  // Verify that the feedback item was cleared.
  EXPECT_TRUE(service->GetTodoFeedbacks().empty());
}

TEST_F(ContextHubPageHandlerTest, DeleteTodoFeedback) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  auto feedback1 = browser::context_hub::mojom::AutoTodoItemFeedback::New();
  feedback1->todo_id = "todo_1";
  feedback1->liked = true;

  auto feedback2 = browser::context_hub::mojom::AutoTodoItemFeedback::New();
  feedback2->todo_id = "todo_2";
  feedback2->liked = false;

  // Add two feedback items.
  base::test::TestFuture<void> set_future1;
  handler_->SetTodoFeedback(std::move(feedback1), set_future1.GetCallback());
  EXPECT_TRUE(set_future1.Wait());

  base::test::TestFuture<void> set_future2;
  handler_->SetTodoFeedback(std::move(feedback2), set_future2.GetCallback());
  EXPECT_TRUE(set_future2.Wait());

  // Verify that the feedback items were added.
  EXPECT_EQ(2u, service->GetTodoFeedbacks().size());

  base::test::TestFuture<void> clear_future;
  handler_->DeleteTodoFeedback("todo_1", clear_future.GetCallback());
  EXPECT_TRUE(clear_future.Wait());

  // Verify that the feedback item for todo_1 was cleared.
  base::test::TestFuture<
      std::vector<browser::context_hub::mojom::AutoTodoItemFeedbackPtr>>
      get_future;
  handler_->GetTodoFeedbacks(get_future.GetCallback());
  std::vector<browser::context_hub::mojom::AutoTodoItemFeedbackPtr> feedbacks =
      get_future.Take();
  ASSERT_EQ(1u, feedbacks.size());
  EXPECT_EQ("todo_2", feedbacks[0]->todo_id);
  EXPECT_FALSE(feedbacks[0]->liked);
}

namespace {

using browser::context_hub::mojom::TopicRating;

browser::context_hub::mojom::TopicFeedbackPtr MakeTopicFeedback(
    const std::string& topic_id,
    TopicRating rating) {
  auto feedback = browser::context_hub::mojom::TopicFeedback::New();
  feedback->id = topic_id;
  feedback->snapshot = browser::context_hub::mojom::TopicSnapshot::New(
      "Title " + topic_id, "🔵", /*overview=*/"",
      std::vector<base::Time>{base::Time::Now() - base::Hours(1)},
      base::Time::Now());
  feedback->rating = rating;
  if (rating == TopicRating::kDisliked) {
    feedback->defects = {
        browser::context_hub::mojom::TopicDefectCategory::kTooBroad};
  }
  return feedback;
}

}  // namespace

TEST_F(ContextHubPageHandlerTest, SetAndGetTopicFeedbacks) {
  auto expected = MakeTopicFeedback("topic_1", TopicRating::kDisliked);

  base::test::TestFuture<void> set_future;
  handler_->SetTopicFeedback(expected.Clone(), set_future.GetCallback());
  EXPECT_TRUE(set_future.Wait());

  base::test::TestFuture<
      std::vector<browser::context_hub::mojom::TopicFeedbackPtr>>
      get_future;
  handler_->GetTopicFeedbacks(get_future.GetCallback());
  std::vector<browser::context_hub::mojom::TopicFeedbackPtr> feedbacks =
      get_future.Take();
  ASSERT_EQ(1u, feedbacks.size());
  EXPECT_TRUE(mojo::Equals(expected, feedbacks[0]));
}

TEST_F(ContextHubPageHandlerTest, DeleteTopicFeedback) {
  base::test::TestFuture<void> set_future1;
  handler_->SetTopicFeedback(MakeTopicFeedback("topic_1", TopicRating::kLiked),
                             set_future1.GetCallback());
  EXPECT_TRUE(set_future1.Wait());
  base::test::TestFuture<void> set_future2;
  handler_->SetTopicFeedback(
      MakeTopicFeedback("topic_2", TopicRating::kDisliked),
      set_future2.GetCallback());
  EXPECT_TRUE(set_future2.Wait());

  base::test::TestFuture<void> delete_future;
  handler_->DeleteTopicFeedback("topic_1", delete_future.GetCallback());
  EXPECT_TRUE(delete_future.Wait());

  base::test::TestFuture<
      std::vector<browser::context_hub::mojom::TopicFeedbackPtr>>
      get_future;
  handler_->GetTopicFeedbacks(get_future.GetCallback());
  std::vector<browser::context_hub::mojom::TopicFeedbackPtr> feedbacks =
      get_future.Take();
  ASSERT_EQ(1u, feedbacks.size());
  EXPECT_EQ("topic_2", feedbacks[0]->id);
  EXPECT_EQ(TopicRating::kDisliked, feedbacks[0]->rating);
}

TEST_F(ContextHubPageHandlerTest, ClearTopicFeedbacks) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  base::test::TestFuture<void> set_future;
  handler_->SetTopicFeedback(MakeTopicFeedback("topic_1", TopicRating::kLiked),
                             set_future.GetCallback());
  EXPECT_TRUE(set_future.Wait());
  EXPECT_EQ(1u, service->GetTopicFeedbacks().size());

  base::test::TestFuture<void> clear_future;
  handler_->ClearTopicFeedbacks(clear_future.GetCallback());
  EXPECT_TRUE(clear_future.Wait());
  EXPECT_TRUE(service->GetTopicFeedbacks().empty());
}

TEST_F(ContextHubPageHandlerTest, SetTopicFeedback_EmptyId_ReportsBadMessage) {
  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;
  handler_->SetTopicFeedback(
      MakeTopicFeedback(/*topic_id=*/"", TopicRating::kLiked),
      base::DoNothing());
  EXPECT_EQ("SetTopicFeedback requires a topic id.",
            bad_message_observer.WaitForBadMessage());

  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  EXPECT_TRUE(service->GetTopicFeedbacks().empty());
}

TEST_F(ContextHubPageHandlerTest,
       DeleteTopicFeedback_EmptyId_ReportsBadMessage) {
  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;
  handler_->DeleteTopicFeedback(/*topic_id=*/"", base::DoNothing());
  EXPECT_EQ("DeleteTopicFeedback requires a topic id.",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(ContextHubPageHandlerTest, GetConfirmedTabGroups) {
  auto* sync_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(&profile_);
  base::Uuid uuid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroup group(u"Test Group",
                                  tab_groups::TabGroupColorId::kBlue, {},
                                  /*position=*/std::nullopt, uuid,
                                  tab_groups::test::GenerateRandomTabGroupID());
  tab_groups::SavedTabGroupTab tab(
      GURL("https://example.com"), u"Example", group.saved_guid(),
      /*position=*/0, /*saved_tab_guid=*/std::nullopt, /*local_tab_id=*/1);
  group.AddTabLocally(tab);
  sync_service->AddGroup(group);

  base::test::TestFuture<std::vector<browser::context_hub::mojom::TabGroupPtr>>
      future;
  handler_->GetConfirmedTabGroups(future.GetCallback());
  auto groups = future.Take();
  ASSERT_EQ(1u, groups.size());
  EXPECT_EQ(uuid, groups[0]->saved_guid);
  EXPECT_EQ("Test Group", groups[0]->label);
}

TEST_F(ContextHubPageHandlerTest, RemoveConfirmedTabGroup_InvalidGuid) {
  base::Uuid invalid_uuid;
  base::test::TestFuture<void> future;
  handler_->RemoveConfirmedTabGroup(invalid_uuid, future.GetCallback());
  EXPECT_TRUE(future.Wait());
}

TEST_F(ContextHubPageHandlerTest, CloseConfirmedTabGroup_InvalidGuid) {
  base::Uuid invalid_uuid;
  base::test::TestFuture<void> future;
  handler_->CloseConfirmedTabGroup(invalid_uuid, future.GetCallback());
  EXPECT_TRUE(future.Wait());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextHubPageHandlerTest, ConfirmAllTabGroups) {
  EXPECT_CALL(*mock_tab_provider_, ConfirmTabGroups(_))
      .WillOnce(testing::Return(true));
  base::test::TestFuture<bool> future;
  handler_->ConfirmAllTabGroups(future.GetCallback());
  EXPECT_TRUE(future.Get());
}

TEST_F(ContextHubPageHandlerTest, ConfirmAllTabGroups_NoGroupsEndsSession) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  service->AddTabGroupChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_USER,
      "keep work and personal separate");

  // Nothing to confirm: the tab provider creates no group.
  EXPECT_CALL(*mock_tab_provider_, ConfirmTabGroups(_))
      .WillOnce(testing::Return(false));
  EXPECT_CALL(*GetMockOptimizationGuideService(), ExecuteModel(_, _, _, _))
      .Times(0);

  base::test::TestFuture<bool> future;
  handler_->ConfirmAllTabGroups(future.GetCallback());
  EXPECT_FALSE(future.Get());

  // "Create groups" still ends the session: no refinement, history cleared.
  EXPECT_TRUE(service->GetTabGroupChatHistory().empty());
}

TEST_F(ContextHubPageHandlerTest,
       ConfirmAllTabGroups_EndsSessionAndRefinesPreferences) {
  ContextHubService* service =
      ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  // A session: one suggested group and a follow-up prompt from the user.
  TabGroupEntry group{
      .label = "Work",
      .tab_ids = {1, 2},
  };
  base::test::TestFuture<void> replace_future;
  service->ReplaceTabGroups({group}, replace_future.GetCallback());
  ASSERT_TRUE(replace_future.Wait());
  service->AddTabGroupChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::ROLE_USER,
      "keep work and personal separate");

  EXPECT_CALL(*mock_tab_provider_, ConfirmTabGroups(_))
      .WillOnce(testing::Return(true));
  optimization_guide::proto::ContextHubRequest request;
  EXPECT_CALL(
      *GetMockOptimizationGuideService(),
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kContextHub, _,
                   _, _))
      .WillOnce(
          [&request](
              optimization_guide::ModelBasedCapabilityKey feature,
              const google::protobuf::MessageLite& request_metadata,
              const optimization_guide::ModelExecutionOptions& options,
              optimization_guide::OptimizationGuideModelExecutionResultCallback
                  callback) {
            ASSERT_EQ(request_metadata.GetTypeName(), request.GetTypeName());
            request = static_cast<
                const optimization_guide::proto::ContextHubRequest&>(
                request_metadata);
            std::move(callback).Run(
                optimization_guide::OptimizationGuideModelExecutionResult(),
                nullptr);
          });

  base::test::TestFuture<bool> future;
  handler_->ConfirmAllTabGroups(future.GetCallback());
  EXPECT_TRUE(future.Get());

  EXPECT_EQ(request.request_type(),
            optimization_guide::proto::
                CONTEXT_HUB_REQUEST_TYPE_AUTO_TAB_GROUPS_PREFERENCE_REFINEMENT);
  ASSERT_EQ(request.chat_history_size(), 1);
  EXPECT_EQ(request.chat_history(0).message_content(),
            "keep work and personal separate");
  EXPECT_TRUE(service->GetTabGroupChatHistory().empty());
}

TEST_F(ContextHubPageHandlerTest, RemoveConfirmedTabGroup) {
  auto* sync_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(&profile_);
  base::Uuid uuid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroup group(u"Test Group",
                                  tab_groups::TabGroupColorId::kBlue, {},
                                  /*position=*/std::nullopt, uuid);
  sync_service->AddGroup(group);

  EXPECT_CALL(*mock_tab_provider_, UngroupGroupFromTabstripIfOpen(uuid));

  base::test::TestFuture<void> future;
  handler_->RemoveConfirmedTabGroup(uuid, future.GetCallback());
  EXPECT_TRUE(future.Wait());
}

TEST_F(ContextHubPageHandlerTest, CloseConfirmedTabGroup) {
  auto* sync_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(&profile_);
  base::Uuid uuid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroup group(u"Test Group",
                                  tab_groups::TabGroupColorId::kBlue, {},
                                  /*position=*/std::nullopt, uuid);
  sync_service->AddGroup(group);

  EXPECT_CALL(*mock_tab_provider_, RemoveGroupFromTabstripIfOpen(uuid));

  base::test::TestFuture<void> future;
  handler_->CloseConfirmedTabGroup(uuid, future.GetCallback());
  EXPECT_TRUE(future.Wait());
}

TEST_F(ContextHubPageHandlerTest, RemoveAllConfirmedTabGroups) {
  auto* sync_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(&profile_);
  base::Uuid uuid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroup group(u"Test Group",
                                  tab_groups::TabGroupColorId::kBlue, {},
                                  /*position=*/std::nullopt, uuid,
                                  tab_groups::test::GenerateRandomTabGroupID());
  tab_groups::SavedTabGroupTab tab(
      GURL("https://example.com"), u"Example", group.saved_guid(),
      /*position=*/0, /*saved_tab_guid=*/std::nullopt, /*local_tab_id=*/1);
  group.AddTabLocally(tab);
  sync_service->AddGroup(group);

  EXPECT_CALL(*mock_tab_provider_, UngroupGroupFromTabstripIfOpen(uuid));

  base::test::TestFuture<void> future;
  handler_->RemoveAllConfirmedTabGroups(future.GetCallback());
  EXPECT_TRUE(future.Wait());
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ContextHubPageHandlerTest, GetSaveToMemoryBankContext_NotFound) {
  base::test::TestFuture<
      browser::context_hub::mojom::SaveToMemoryBankContextPtr>
      future;
  handler_->GetSaveToMemoryBankContext(future.GetCallback());
  EXPECT_FALSE(future.Get());
}

TEST_F(ContextHubPageHandlerTest,
       GetSaveToMemoryBankContext_WithTextSelectionContext) {
  auto* service = ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  MemoryBankEntry entry(MemoryBankType::kTextSelection,
                        GURL("https://example.com/test"), "Test Title",
                        "Test Snippet");
  service->SetPendingMemoryBankEntry(std::move(entry));

  base::test::TestFuture<
      browser::context_hub::mojom::SaveToMemoryBankContextPtr>
      future;
  handler_->GetSaveToMemoryBankContext(future.GetCallback());

  browser::context_hub::mojom::SaveToMemoryBankContextPtr context =
      future.Take();
  ASSERT_TRUE(context);
  EXPECT_EQ(context->url, GURL("https://example.com/test"));
  EXPECT_EQ(context->tab_title, "Test Title");
  EXPECT_EQ(context->selected_text, "Test Snippet");
  EXPECT_FALSE(context->image_url.has_value());
}

TEST_F(ContextHubPageHandlerTest, GetSaveToMemoryBankContext_WithTabContext) {
  auto* service = ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  MemoryBankEntry entry(MemoryBankType::kTab, GURL("https://example.com/test"),
                        "Test Title", "Page Inner Text");
  service->SetPendingMemoryBankEntry(std::move(entry));

  base::test::TestFuture<
      browser::context_hub::mojom::SaveToMemoryBankContextPtr>
      future;
  handler_->GetSaveToMemoryBankContext(future.GetCallback());

  browser::context_hub::mojom::SaveToMemoryBankContextPtr context =
      future.Take();
  ASSERT_TRUE(context);
  EXPECT_EQ(context->url, GURL("https://example.com/test"));
  EXPECT_EQ(context->tab_title, "Test Title");
  EXPECT_FALSE(context->selected_text.has_value());
  EXPECT_FALSE(context->image_url.has_value());
}

TEST_F(ContextHubPageHandlerTest, GetSaveToMemoryBankContext_WithImageContext) {
  auto* service = ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  MemoryBankEntry entry(
      MemoryBankType::kImage, GURL("https://example.com/test"), "Test Title",
      /*selected_text=*/std::nullopt, GURL("https://example.com/image.png"));
  service->SetPendingMemoryBankEntry(std::move(entry));

  base::test::TestFuture<
      browser::context_hub::mojom::SaveToMemoryBankContextPtr>
      future;
  handler_->GetSaveToMemoryBankContext(future.GetCallback());

  browser::context_hub::mojom::SaveToMemoryBankContextPtr context =
      future.Take();
  ASSERT_TRUE(context);
  EXPECT_EQ(context->url, GURL("https://example.com/test"));
  EXPECT_EQ(context->tab_title, "Test Title");
  EXPECT_FALSE(context->selected_text.has_value());
  EXPECT_EQ(context->image_url, GURL("https://example.com/image.png"));
}

TEST_F(ContextHubPageHandlerTest,
       GetSaveToMemoryBankContext_TruncatesLargeSnippet) {
  auto* service = ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  std::string long_snippet(500, 'a');
  MemoryBankEntry entry(MemoryBankType::kTextSelection,
                        GURL("https://example.com/test"), "Test Title",
                        long_snippet);
  service->SetPendingMemoryBankEntry(std::move(entry));

  base::test::TestFuture<
      browser::context_hub::mojom::SaveToMemoryBankContextPtr>
      future;
  handler_->GetSaveToMemoryBankContext(future.GetCallback());

  browser::context_hub::mojom::SaveToMemoryBankContextPtr context =
      future.Take();
  ASSERT_TRUE(context);
  EXPECT_EQ(context->selected_text->length(), 300u);
  EXPECT_EQ(context->selected_text, std::string(300, 'a'));
}

TEST_F(ContextHubPageHandlerTest, SaveMemoryBankEntry_WithContext) {
  auto* service = ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  MemoryBankEntry entry(MemoryBankType::kTextSelection,
                        GURL("https://example.com/test"), "Test Title",
                        "Test Snippet");
  service->SetPendingMemoryBankEntry(std::move(entry));

  auto annotations =
      browser::context_hub::mojom::MemoryBankEntryAnnotations::New();
  annotations->note = "Test Note";
  annotations->collection = "Test Collection";
  annotations->tags = std::vector<std::string>{"tag1"};

  base::test::TestFuture<bool> future;
  handler_->SaveMemoryBankEntry(std::move(annotations), future.GetCallback());
  EXPECT_TRUE(future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> entries_future;
  service->GetAllEntries(entries_future.GetCallback());
  auto entries = entries_future.Take();
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0].note, "Test Note");
  EXPECT_EQ(entries[0].collection, "Test Collection");
  EXPECT_THAT(entries[0].tags, testing::ElementsAre("tag1"));
}

TEST_F(ContextHubPageHandlerTest, UpdateMemoryBankEntryAnnotations_Success) {
  auto* service = ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  MemoryBankEntry entry(MemoryBankType::kTextSelection,
                        GURL("https://example.com/test"), "Test Title",
                        "Test Snippet");
  entry.tags = {"old_tag"};
  entry.note = "Old Note";
  entry.collection = "Old Collection";

  base::test::TestFuture<bool> save_future;
  service->SaveMemoryBankEntry(std::move(entry), save_future.GetCallback());
  EXPECT_TRUE(save_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> entries_future;
  service->GetAllEntries(entries_future.GetCallback());
  auto entries = entries_future.Take();
  ASSERT_EQ(entries.size(), 1u);
  int64_t id = entries[0].id;

  auto new_annotations =
      browser::context_hub::mojom::MemoryBankEntryAnnotations::New();
  new_annotations->note = "New Note";
  new_annotations->collection = "New Collection";
  new_annotations->tags = std::vector<std::string>{"new_tag1", "new_tag2"};

  base::test::TestFuture<bool> replace_future;
  handler_->UpdateMemoryBankEntryAnnotations(id, std::move(new_annotations),
                                             replace_future.GetCallback());
  EXPECT_TRUE(replace_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> updated_entries_future;
  service->GetAllEntries(updated_entries_future.GetCallback());
  auto updated_entries = updated_entries_future.Take();
  ASSERT_EQ(updated_entries.size(), 1u);
  EXPECT_EQ(updated_entries[0].id, id);
  EXPECT_EQ(updated_entries[0].note, "New Note");
  EXPECT_EQ(updated_entries[0].collection, "New Collection");
  EXPECT_THAT(updated_entries[0].tags,
              testing::ElementsAre("new_tag1", "new_tag2"));
}

TEST_F(ContextHubPageHandlerTest, UpdateMemoryBankEntryAnnotations_NotFound) {
  auto new_annotations =
      browser::context_hub::mojom::MemoryBankEntryAnnotations::New();
  new_annotations->note = "Note";

  base::test::TestFuture<bool> replace_future;
  handler_->UpdateMemoryBankEntryAnnotations(999999, std::move(new_annotations),
                                             replace_future.GetCallback());
  EXPECT_FALSE(replace_future.Get());
}

TEST_F(ContextHubPageHandlerTest, UploadMemoryBankEntries_Empty) {
  base::test::TestFuture<bool> upload_future;
  handler_->UploadMemoryBankEntries({}, upload_future.GetCallback());
  EXPECT_FALSE(upload_future.Get());
}

TEST_F(ContextHubPageHandlerTest, UploadMemoryBankEntries_InvalidUrl) {
  MemoryBankEntry invalid_entry(MemoryBankType::kTab, GURL(),
                                "Invalid URL Tab");

  base::test::TestFuture<bool> upload_future;
  handler_->UploadMemoryBankEntries({std::move(invalid_entry)},
                                    upload_future.GetCallback());
  EXPECT_FALSE(upload_future.Get());
}

TEST_F(ContextHubPageHandlerTest,
       UploadMemoryBankEntries_UnsafeSchemeRejected) {
  MemoryBankEntry js_entry(MemoryBankType::kTab, GURL("javascript:alert(1)"),
                           "JS Injection Tab");

  base::test::TestFuture<bool> upload_future;
  handler_->UploadMemoryBankEntries({std::move(js_entry)},
                                    upload_future.GetCallback());
  EXPECT_FALSE(upload_future.Get());
}

TEST_F(ContextHubPageHandlerTest, UploadMemoryBankEntries_Success) {
  auto* service = ContextHubServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);

  MemoryBankEntry entry1(MemoryBankType::kTextSelection,
                         GURL("https://example.com/first"), "First Entry",
                         "Selected snippet");
  entry1.id = 123;
  entry1.tags = {"tag1", "tag2"};
  entry1.note = "Note 1";
  entry1.collection = "Work";

  MemoryBankEntry entry2(MemoryBankType::kTab,
                         GURL("https://example.com/second"), "Second Entry");
  entry2.id = 456;

  base::test::TestFuture<bool> upload_future;
  handler_->UploadMemoryBankEntries({std::move(entry1), std::move(entry2)},
                                    upload_future.GetCallback());
  EXPECT_TRUE(upload_future.Get());

  base::test::TestFuture<std::vector<MemoryBankEntry>> entries_future;
  service->GetAllEntries(entries_future.GetCallback());
  auto saved_entries = entries_future.Take();
  ASSERT_EQ(saved_entries.size(), 2u);

  EXPECT_EQ(saved_entries[0].type, MemoryBankType::kTextSelection);
  EXPECT_EQ(saved_entries[0].url, GURL("https://example.com/first"));
  EXPECT_EQ(saved_entries[0].tab_title, "First Entry");
  EXPECT_EQ(saved_entries[0].selected_text, "Selected snippet");
  EXPECT_THAT(saved_entries[0].tags, testing::ElementsAre("tag1", "tag2"));
  EXPECT_EQ(saved_entries[0].note, "Note 1");
  EXPECT_EQ(saved_entries[0].collection, "Work");
  EXPECT_NE(saved_entries[0].id, 123);

  EXPECT_EQ(saved_entries[1].type, MemoryBankType::kTab);
  EXPECT_EQ(saved_entries[1].url, GURL("https://example.com/second"));
  EXPECT_EQ(saved_entries[1].tab_title, "Second Entry");
  EXPECT_NE(saved_entries[1].id, 456);
}

TEST_F(ContextHubPageHandlerTest, ExecuteSmartSearch_Success) {
  personal_context::proto::SmartSearchResponse expected_response;

  personal_context::proto::SmartSearchItem* item =
      expected_response.mutable_natural_language_query()->add_items();
  item->set_description("Document discussing project plan.");
  personal_context::proto::SourceReference* ref = item->add_source_references();
  ref->mutable_drive()->set_name("Project Plan 2026");
  ref->mutable_drive()->set_url("https://docs.google.com/document/d/123");

  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      *GetMockService(),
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
            const auto& smart_search_request =
                static_cast<const personal_context::proto::SmartSearchRequest&>(
                    request_metadata);
            EXPECT_TRUE(smart_search_request.has_natural_language_query());
            EXPECT_EQ(
                "project",
                smart_search_request.natural_language_query().input_query());
            std::move(callback).Run(personal_context::FetchContextResult(
                base::ok(std::move(any_response))));
          });

  base::test::TestFuture<
      const std::vector<personal_context::proto::SmartSearchItem>&>
      future;
  handler_->ExecuteSmartSearch("project", future.GetCallback());

  const auto& results = future.Get();
  ASSERT_EQ(1u, results.size());

  EXPECT_EQ("Document discussing project plan.", results[0].description());
  ASSERT_EQ(1, results[0].source_references_size());
  EXPECT_TRUE(results[0].source_references(0).has_drive());
  EXPECT_EQ("Project Plan 2026",
            results[0].source_references(0).drive().name());
  EXPECT_EQ("https://docs.google.com/document/d/123",
            results[0].source_references(0).drive().url());
}

TEST_F(ContextHubPageHandlerTest, ExecuteSmartSearch_Failure) {
  EXPECT_CALL(
      *GetMockService(),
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
  handler_->ExecuteSmartSearch("project", future.GetCallback());

  const auto& results = future.Get();
  EXPECT_TRUE(results.empty());
}

TEST_F(ContextHubPageHandlerTest, ExecuteSmartSearch_EmptyResults) {
  personal_context::proto::SmartSearchResponse expected_response;
  expected_response.mutable_natural_language_query();
  personal_context::proto::Any any_response;
  expected_response.SerializeToString(any_response.mutable_value());

  EXPECT_CALL(
      *GetMockService(),
      FetchContext(personal_context::proto::CONTEXT_MEMORY_FEATURE_SMART_SEARCH,
                   _, _, _))
      .WillOnce(RunOnceCallback<3>(
          personal_context::FetchContextResult(base::ok(any_response))));

  base::test::TestFuture<
      const std::vector<personal_context::proto::SmartSearchItem>&>
      future;
  handler_->ExecuteSmartSearch("nonexistent", future.GetCallback());

  const auto& results = future.Get();
  EXPECT_TRUE(results.empty());
}

TEST_F(ContextHubPageHandlerTest, GetTopics_MapsResolvedJourneys) {
  history::journeys::Journey journey(
      "test-topic-id", "Test Topic Title", base::Time::FromTimeT(1000),
      "Test Topic Emoji", "Test Topic Long Description",
      "Test Topic Short Description",
      {history::journeys::JourneyVisit(GURL("https://example.com/visit"),
                                       u"Test Visit Title",
                                       base::Time::FromTimeT(500),
                                       /*is_foreign=*/false)},
      {history::journeys::JourneyContinuationQuery(
          "Test Continuation Query Title", "Test Continuation Query Prompt")},
      {history::journeys::JourneyVisitCollection(
          "Test Collection Title",
          {history::journeys::JourneyVisit(
              GURL("https://example.com/collection-item"),
              u"Test Collection Item Title", base::Time::FromTimeT(600),
              /*is_foreign=*/false)})});

  EXPECT_CALL(*GetMockHistoryService(), GetAllJourneys(_, _))
      .WillOnce(
          [&journey](history::HistoryService::GetAllJourneysCallback callback,
                     base::CancelableTaskTracker* tracker) {
            std::move(callback).Run({journey});
            return base::CancelableTaskTracker::kBadTaskId;
          });

  base::test::TestFuture<std::vector<browser::context_hub::mojom::TopicPtr>>
      future;
  handler_->GetTopics(future.GetCallback());

  const auto& topics = future.Get();
  ASSERT_EQ(topics.size(), 1u);
  EXPECT_EQ(topics[0]->id, "test-topic-id");
  EXPECT_EQ(topics[0]->title, "Test Topic Title");
  EXPECT_EQ(topics[0]->creation_time, base::Time::FromTimeT(1000));
  EXPECT_EQ(topics[0]->emoji, "Test Topic Emoji");
  EXPECT_EQ(topics[0]->overview, "Test Topic Long Description");
  EXPECT_EQ(topics[0]->short_overview, "Test Topic Short Description");

  ASSERT_EQ(topics[0]->visits.size(), 1u);
  EXPECT_EQ(topics[0]->visits[0]->url, GURL("https://example.com/visit"));
  EXPECT_EQ(topics[0]->visits[0]->title, "Test Visit Title");
  EXPECT_EQ(topics[0]->visits[0]->visit_time, base::Time::FromTimeT(500));

  ASSERT_EQ(topics[0]->continuation_queries.size(), 1u);
  EXPECT_EQ(topics[0]->continuation_queries[0]->title,
            "Test Continuation Query Title");
  EXPECT_EQ(topics[0]->continuation_queries[0]->prompt,
            "Test Continuation Query Prompt");

  ASSERT_EQ(topics[0]->collections.size(), 1u);
  EXPECT_EQ(topics[0]->collections[0]->title, "Test Collection Title");
  ASSERT_EQ(topics[0]->collections[0]->items.size(), 1u);
  EXPECT_EQ(topics[0]->collections[0]->items[0]->title,
            "Test Collection Item Title");
  EXPECT_EQ(topics[0]->collections[0]->items[0]->url,
            GURL("https://example.com/collection-item"));
  EXPECT_FALSE(topics[0]->collections[0]->items[0]->site_name);
  EXPECT_EQ(topics[0]->collections[0]->items[0]->visit_time,
            base::Time::FromTimeT(600));
}

TEST_F(ContextHubPageHandlerTest, GetTopics_NoJourneys) {
  EXPECT_CALL(*GetMockHistoryService(), GetAllJourneys(_, _))
      .WillOnce([](history::HistoryService::GetAllJourneysCallback callback,
                   base::CancelableTaskTracker* tracker) {
        std::move(callback).Run({});
        return base::CancelableTaskTracker::kBadTaskId;
      });

  base::test::TestFuture<std::vector<browser::context_hub::mojom::TopicPtr>>
      future;
  handler_->GetTopics(future.GetCallback());

  EXPECT_THAT(future.Get(), IsEmpty());
}

TEST_F(ContextHubPageHandlerTest, GetTopic_MapsResolvedJourney) {
  history::journeys::Journey journey(
      "test-topic-id", "Test Topic Title", base::Time::FromTimeT(1000),
      "Test Topic Emoji", "Test Topic Long Description",
      "Test Topic Short Description",
      {history::journeys::JourneyVisit(GURL("https://example.com/visit"),
                                       u"Test Visit Title",
                                       base::Time::FromTimeT(500),
                                       /*is_foreign=*/false)},
      {history::journeys::JourneyContinuationQuery(
          "Test Continuation Query Title", "Test Continuation Query Prompt")});

  EXPECT_CALL(*GetMockHistoryService(), GetJourney("test-topic-id", _, _))
      .WillOnce([&journey](const std::string& journey_id,
                           history::HistoryService::GetJourneyCallback callback,
                           base::CancelableTaskTracker* tracker) {
        std::move(callback).Run(journey);
        return base::CancelableTaskTracker::kBadTaskId;
      });

  base::test::TestFuture<browser::context_hub::mojom::TopicPtr> future;
  handler_->GetTopic("test-topic-id", future.GetCallback());

  const browser::context_hub::mojom::TopicPtr& topic = future.Get();
  ASSERT_TRUE(topic);
  EXPECT_EQ(topic->id, "test-topic-id");
  EXPECT_EQ(topic->title, "Test Topic Title");
  EXPECT_EQ(topic->creation_time, base::Time::FromTimeT(1000));
  EXPECT_EQ(topic->emoji, "Test Topic Emoji");
  EXPECT_EQ(topic->overview, "Test Topic Long Description");
  EXPECT_EQ(topic->short_overview, "Test Topic Short Description");

  ASSERT_EQ(topic->visits.size(), 1u);
  EXPECT_EQ(topic->visits[0]->url, GURL("https://example.com/visit"));
  EXPECT_EQ(topic->visits[0]->title, "Test Visit Title");
  EXPECT_EQ(topic->visits[0]->visit_time, base::Time::FromTimeT(500));

  ASSERT_EQ(topic->continuation_queries.size(), 1u);
  EXPECT_EQ(topic->continuation_queries[0]->title,
            "Test Continuation Query Title");
  EXPECT_EQ(topic->continuation_queries[0]->prompt,
            "Test Continuation Query Prompt");
}

TEST_F(ContextHubPageHandlerTest, GetTopic_NotFound) {
  EXPECT_CALL(*GetMockHistoryService(), GetJourney("missing", _, _))
      .WillOnce([](const std::string& journey_id,
                   history::HistoryService::GetJourneyCallback callback,
                   base::CancelableTaskTracker* tracker) {
        std::move(callback).Run(std::nullopt);
        return base::CancelableTaskTracker::kBadTaskId;
      });

  base::test::TestFuture<browser::context_hub::mojom::TopicPtr> future;
  handler_->GetTopic("missing", future.GetCallback());

  EXPECT_FALSE(future.Get());
}

TEST_F(ContextHubPageHandlerTest, GetTopic_EmptyId_DoesNotQueryHistory) {
  EXPECT_CALL(*GetMockHistoryService(), GetJourney).Times(0);

  base::test::TestFuture<browser::context_hub::mojom::TopicPtr> future;
  handler_->GetTopic("", future.GetCallback());

  EXPECT_FALSE(future.Get());
}

TEST_F(ContextHubPageHandlerTest,
       GetTopicsFeedbackExportPreview_FishfoodDisabled_ReportsBadMessage) {
  EXPECT_CALL(*GetMockHistoryService(), GetAnnotatedVisits).Times(0);

  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;
  handler_->GetTopicsFeedbackExportPreview(5, base::DoNothing());
  EXPECT_EQ("GetTopicsFeedbackExportPreview requires fishfood feedback.",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(ContextHubPageHandlerTest,
       GenerateTopicsFeedbackBundle_FishfoodDisabled_ReportsBadMessage) {
  EXPECT_CALL(*GetMockHistoryService(), GetAnnotatedVisits).Times(0);

  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;
  handler_->GenerateTopicsFeedbackBundle(
      browser::context_hub::mojom::TopicsFeedbackExportOptions::New(),
      base::DoNothing());
  EXPECT_EQ("GenerateTopicsFeedbackBundle requires fishfood feedback.",
            bad_message_observer.WaitForBadMessage());
}

class ContextHubPageHandlerTopicsExportTest : public ContextHubPageHandlerTest {
 public:
  ContextHubPageHandlerTopicsExportTest() {
    fishfood_feature_list_.InitAndEnableFeatureWithParameters(
        browser::context_hub::mojom::kTopics, {{"fishfood_feedback", "true"}});
  }

 protected:
  static history::AnnotatedVisit MakeAnnotatedVisit(
      const GURL& url,
      const std::u16string& title,
      base::Time visit_time,
      const std::string& originator_cache_guid) {
    history::AnnotatedVisit visit;
    visit.url_row = history::URLRow(url);
    visit.url_row.set_title(title);
    visit.visit_row.visit_time = visit_time;
    visit.visit_row.originator_cache_guid = originator_cache_guid;
    return visit;
  }

  // Makes the mock HistoryService reply with one Topic containing a visit to
  // example.com 1 hour ago and one 20 days ago, before any export window; the
  // visit 1 hour ago, a synced visit to docs.google.com 2 hours ago, and a
  // chrome:// visit; and 2 unresolvable Topics. Stores the options of the
  // visit query in `query_options_`.
  void ExpectHistoryQueries() {
    const base::Time now = base::Time::Now();
    history::journeys::Journey journey(
        "topic-1", "Topic", now - base::Days(1), std::nullopt, std::nullopt,
        std::nullopt,
        {history::journeys::JourneyVisit(GURL("https://example.com/a"), u"A",
                                         now - base::Hours(1),
                                         /*is_foreign=*/false),
         history::journeys::JourneyVisit(GURL("https://example.com/old"),
                                         u"Old", now - base::Days(20),
                                         /*is_foreign=*/false)});
    EXPECT_CALL(*GetMockHistoryService(), GetAllJourneys(_, _))
        .WillOnce(
            [journey](history::HistoryService::GetAllJourneysCallback callback,
                      base::CancelableTaskTracker* tracker) {
              std::move(callback).Run({journey});
              return base::CancelableTaskTracker::kBadTaskId;
            });
    EXPECT_CALL(*GetMockHistoryService(),
                GetUnresolvableJourneysCountForFishfood(_, _))
        .WillOnce(
            [](history::HistoryService::
                   GetUnresolvableJourneysCountForFishfoodCallback callback,
               base::CancelableTaskTracker* tracker) {
              std::move(callback).Run(2);
              return base::CancelableTaskTracker::kBadTaskId;
            });
    std::vector<history::AnnotatedVisit> visits = {
        MakeAnnotatedVisit(GURL("https://example.com/a"), u"A",
                           now - base::Hours(1), /*originator_cache_guid=*/""),
        MakeAnnotatedVisit(GURL("https://docs.google.com/d"), u"Doc",
                           now - base::Hours(2), "other-device"),
        MakeAnnotatedVisit(GURL("chrome://settings"), u"Settings",
                           now - base::Hours(3), /*originator_cache_guid=*/""),
    };
    EXPECT_CALL(
        *GetMockHistoryService(),
        GetAnnotatedVisits(_, /*compute_redirect_chain_start_properties=*/
                           false,
                           /*get_unclustered_visits_only=*/false, _, _))
        .WillOnce(
            [this, visits](
                const history::QueryOptions& options, bool, bool,
                history::HistoryService::GetAnnotatedVisitsCallback callback,
                base::CancelableTaskTracker* tracker) {
              query_options_ = options;
              std::move(callback).Run(visits);
              return base::CancelableTaskTracker::kBadTaskId;
            });
  }

  base::test::ScopedFeatureList fishfood_feature_list_;
  history::QueryOptions query_options_;
};

TEST_F(ContextHubPageHandlerTopicsExportTest, GetTopicsFeedbackExportPreview) {
  ExpectHistoryQueries();

  base::test::TestFuture<
      browser::context_hub::mojom::TopicsFeedbackExportPreviewPtr>
      future;
  handler_->GetTopicsFeedbackExportPreview(3, future.GetCallback());
  browser::context_hub::mojom::TopicsFeedbackExportPreviewPtr preview =
      future.Take();

  EXPECT_EQ(base::Time::Now() - base::Days(3), query_options_.begin_time);
  EXPECT_EQ(history::QueryOptions::KEEP_ALL_DUPLICATES,
            query_options_.duplicate_policy);
  ASSERT_TRUE(preview);
  EXPECT_EQ(1u, preview->stats->topics);
  EXPECT_EQ(2u, preview->stats->visits);
  EXPECT_EQ(1u, preview->stats->unclustered_visits);
  EXPECT_EQ(2u, preview->stats->unresolvable_topics);
  ASSERT_EQ(2u, preview->domains.size());
  EXPECT_EQ("docs.google.com", preview->domains[0]->domain);
  EXPECT_TRUE(preview->domains[0]->default_excluded);
  EXPECT_EQ("example.com", preview->domains[1]->domain);
  EXPECT_FALSE(preview->domains[1]->default_excluded);
}

TEST_F(ContextHubPageHandlerTopicsExportTest,
       GetTopicsFeedbackExportPreview_ClampsWindow) {
  ExpectHistoryQueries();

  base::test::TestFuture<
      browser::context_hub::mojom::TopicsFeedbackExportPreviewPtr>
      future;
  handler_->GetTopicsFeedbackExportPreview(0, future.GetCallback());
  ASSERT_TRUE(future.Wait());

  EXPECT_EQ(base::Time::Now() - base::Days(1), query_options_.begin_time);
}

TEST_F(ContextHubPageHandlerTopicsExportTest, GenerateTopicsFeedbackBundle) {
  base::test::TestFuture<void> set_future;
  handler_->SetTopicFeedback(MakeTopicFeedback("topic-1", TopicRating::kLiked),
                             set_future.GetCallback());
  ASSERT_TRUE(set_future.Wait());
  ExpectHistoryQueries();

  auto options =
      browser::context_hub::mojom::TopicsFeedbackExportOptions::New();
  options->window_days = 30;
  options->excluded_domains = {"docs.google.com"};
  options->missing_topics = "Gardening";
  base::test::TestFuture<const std::string&> future;
  handler_->GenerateTopicsFeedbackBundle(std::move(options),
                                         future.GetCallback());
  std::optional<base::DictValue> bundle =
      base::JSONReader::ReadDict(future.Get(), base::JSON_PARSE_RFC);

  const base::Time window_start = base::Time::Now() - base::Days(14);
  EXPECT_EQ(window_start, query_options_.begin_time);
  ASSERT_TRUE(bundle);
  EXPECT_EQ(14, bundle->FindInt("window_days"));
  EXPECT_EQ(FormatTopicsFeedbackTime(window_start),
            *bundle->FindString("window_start"));
  EXPECT_FALSE(bundle->contains("rater"));
  EXPECT_THAT(*bundle->FindStringByDottedPath("chrome.version"),
              Not(IsEmpty()));
  EXPECT_EQ("true", *bundle->FindStringByDottedPath(
                        "feature_params.Topics.fishfood_feedback"));
  EXPECT_THAT(*bundle->FindDict("stats"), base::test::IsJson(R"({
    "topics": 1,
    "visits": 2,
    "unclustered_visits": 1,
    "unresolvable_topics": 2
  })"));
  const base::ListValue* visits = bundle->FindList("visits");
  ASSERT_TRUE(visits);
  ASSERT_EQ(2u, visits->size());
  const base::DictValue& linked_visit = (*visits)[0].GetDict();
  EXPECT_EQ("https://example.com/a", *linked_visit.FindString("url"));
  EXPECT_EQ("topic-1", *linked_visit.FindString("topic_id"));
  EXPECT_EQ("local", *linked_visit.FindString("device"));
  EXPECT_EQ(false, linked_visit.FindBool("redacted"));
  const base::DictValue& redacted_visit = (*visits)[1].GetDict();
  EXPECT_FALSE(redacted_visit.contains("url"));
  EXPECT_FALSE(redacted_visit.contains("title"));
  EXPECT_EQ("synced", *redacted_visit.FindString("device"));
  EXPECT_EQ(true, redacted_visit.FindBool("redacted"));
  const base::ListValue* feedbacks =
      bundle->FindListByDottedPath("feedback.topics");
  ASSERT_TRUE(feedbacks);
  ASSERT_EQ(1u, feedbacks->size());
  EXPECT_EQ("liked", *(*feedbacks)[0].GetDict().FindString("rating"));
  EXPECT_EQ("Gardening",
            *bundle->FindStringByDottedPath("feedback.missing_topics"));
}

TEST_F(ContextHubPageHandlerTest, GetTopicPageImageUrl_NonWebUrl) {
  for (const GURL& url : {GURL("chrome://settings"), GURL("file:///a"),
                          GURL("javascript:alert(1)"), GURL()}) {
    base::test::TestFuture<const std::optional<GURL>&> future;
    handler_->GetTopicPageImageUrl(url, future.GetCallback());
    EXPECT_FALSE(future.Get()) << url;
  }
}

class ContextHubPageHandlerFaviconColorTest : public ContextHubPageHandlerTest {
 public:
  void SetUp() override {
    ContextHubPageHandlerTest::SetUp();
    favicon_service_ =
        static_cast<testing::NiceMock<favicon::MockFaviconService>*>(
            FaviconServiceFactory::GetInstance()->SetTestingFactoryAndUse(
                &profile_, base::BindOnce([](content::BrowserContext*) {
                  return static_cast<std::unique_ptr<KeyedService>>(
                      std::make_unique<
                          testing::NiceMock<favicon::MockFaviconService>>());
                })));
  }

  // Makes the favicon service reply with a `size`x`size` favicon filled with
  // `color`, or with no favicon if `color` is unset.
  void SetFavicon(std::optional<SkColor> color, int size = 16) {
    ON_CALL(*favicon_service_, GetRawFaviconForPageURL)
        .WillByDefault(
            [color, size](const GURL&, const favicon_base::IconTypeSet&, int,
                          bool, favicon_base::FaviconRawBitmapCallback callback,
                          base::CancelableTaskTracker*) {
              favicon_base::FaviconRawBitmapResult result;
              if (color) {
                result.bitmap_data = gfx::test::CreatePNGBytes(size, *color);
                result.pixel_size = gfx::Size(size, size);
              }
              std::move(callback).Run(result);
              return base::CancelableTaskTracker::kBadTaskId;
            });
  }

  std::optional<SkColor> GetFaviconColor(const GURL& url) {
    base::test::TestFuture<std::optional<SkColor>> future;
    handler_->GetTopicPageFaviconColor(url, future.GetCallback());
    return future.Get();
  }

 protected:
  raw_ptr<testing::NiceMock<favicon::MockFaviconService>> favicon_service_;
};

TEST_F(ContextHubPageHandlerFaviconColorTest, NonWebUrl) {
  SetFavicon(SK_ColorBLUE);
  for (const GURL& url : {GURL("chrome://settings"), GURL("file:///a"),
                          GURL("javascript:alert(1)"), GURL()}) {
    EXPECT_FALSE(GetFaviconColor(url)) << url;
  }
}

TEST_F(ContextHubPageHandlerFaviconColorTest, NoFavicon) {
  SetFavicon(std::nullopt);
  EXPECT_FALSE(GetFaviconColor(GURL("https://example.com/")));
}

TEST_F(ContextHubPageHandlerFaviconColorTest, ReturnsDominantColor) {
  // Lightness 0.38, within the range kept as is.
  const SkColor favicon_color = SkColorSetRGB(0x20, 0x60, 0xA0);
  SetFavicon(favicon_color);
  EXPECT_CALL(*favicon_service_,
              GetRawFaviconForPageURL(
                  GURL("https://example.com/page?q=1"),
                  favicon_base::IconTypeSet({favicon_base::IconType::kFavicon}),
                  _, /*fallback_to_host=*/true, _, _));

  std::optional<SkColor> color =
      GetFaviconColor(GURL("https://example.com/page?q=1"));
  ASSERT_TRUE(color);
  // Allow for rounding in the HSL conversion that clamps the lightness.
  EXPECT_NEAR(SkColorGetR(favicon_color), SkColorGetR(*color), 1);
  EXPECT_NEAR(SkColorGetG(favicon_color), SkColorGetG(*color), 1);
  EXPECT_NEAR(SkColorGetB(favicon_color), SkColorGetB(*color), 1);
  EXPECT_EQ(SK_AlphaOPAQUE, SkColorGetA(*color));
}

TEST_F(ContextHubPageHandlerFaviconColorTest, ClampsLightness) {
  SetFavicon(SK_ColorWHITE);
  std::optional<SkColor> color = GetFaviconColor(GURL("https://example.com/"));
  ASSERT_TRUE(color);
  color_utils::HSL hsl;
  color_utils::SkColorToHSL(*color, &hsl);
  // White is darkened, so the tint behind the favicon isn't white on white.
  EXPECT_LT(hsl.l, 0.7);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextHubPageHandlerTest, OpenUrlsInTabGroup_OnlyOpensWebUrls) {
  std::vector<GURL> opened_urls;
  EXPECT_CALL(*mock_tab_provider_, OpenUrlsInTabGroup("Topic", _))
      .WillOnce([&](const std::string&, base::span<const GURL> urls) {
        opened_urls.assign(urls.begin(), urls.end());
        return true;
      });

  base::test::TestFuture<bool> future;
  handler_->OpenUrlsInTabGroup(
      "Topic",
      {GURL("https://example.com/a"), GURL("file:///etc/passwd"),
       GURL("chrome://settings"), GURL("javascript:alert(1)"),
       GURL("data:text/html,hi"), GURL("not a url"),
       GURL("http://example.com/b")},
      future.GetCallback());

  EXPECT_TRUE(future.Get());
  EXPECT_THAT(opened_urls, testing::ElementsAre(GURL("https://example.com/a"),
                                                GURL("http://example.com/b")));
}

TEST_F(ContextHubPageHandlerTest, OpenUrlsInTabGroup_CapsAfterFiltering) {
  // Rejected URLs come first, so capping before filtering would leave fewer
  // than the maximum number of openable URLs.
  std::vector<GURL> input = {GURL("chrome://settings"), GURL("file:///a"),
                             GURL("javascript:void(0)")};
  std::vector<GURL> expected;
  for (int i = 0; i < 12; ++i) {
    GURL url("https://example.com/" + base::NumberToString(i));
    input.push_back(url);
    if (i < 10) {
      expected.push_back(url);
    }
  }

  std::vector<GURL> opened_urls;
  EXPECT_CALL(*mock_tab_provider_, OpenUrlsInTabGroup(_, _))
      .WillOnce([&](const std::string&, base::span<const GURL> urls) {
        opened_urls.assign(urls.begin(), urls.end());
        return true;
      });

  base::test::TestFuture<bool> future;
  handler_->OpenUrlsInTabGroup("Topic", input, future.GetCallback());

  EXPECT_TRUE(future.Get());
  EXPECT_EQ(opened_urls, expected);
}

TEST_F(ContextHubPageHandlerTest,
       OpenUrlsInTabGroup_NoWebUrls_DoesNotCallTabProvider) {
  EXPECT_CALL(*mock_tab_provider_, OpenUrlsInTabGroup(_, _)).Times(0);

  base::test::TestFuture<bool> future;
  handler_->OpenUrlsInTabGroup(
      "Topic", {GURL("chrome://settings"), GURL("file:///etc/passwd")},
      future.GetCallback());

  EXPECT_FALSE(future.Get());
}

TEST_F(ContextHubPageHandlerTest,
       OpenUrlsInTabGroup_FeaturesDisabled_ReportsBadMessage) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {},
      {browser::context_hub::mojom::kAutoTodos, launchpad::features::kLaunchpad,
       browser::context_hub::mojom::kTopics,
       browser::context_hub::mojom::kSmartSearch});

  EXPECT_CALL(*mock_tab_provider_, OpenUrlsInTabGroup(_, _)).Times(0);

  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;
  handler_->OpenUrlsInTabGroup("Topic", {GURL("https://example.com/a")},
                               base::DoNothing());

  EXPECT_EQ(
      "OpenUrlsInTabGroup cannot be called without AutoTodos, Launchpad, "
      "Topics, or SmartSearch enabled.",
      bad_message_observer.WaitForBadMessage());
}

TEST_F(ContextHubPageHandlerTest,
       OpenUrlsInTabGroup_AutoTodosOnlyEnabled_Succeeds) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {browser::context_hub::mojom::kAutoTodos},
      {launchpad::features::kLaunchpad, browser::context_hub::mojom::kTopics,
       browser::context_hub::mojom::kSmartSearch});

  std::vector<GURL> opened_urls;
  EXPECT_CALL(*mock_tab_provider_, OpenUrlsInTabGroup("History Todo", _))
      .WillOnce([&](const std::string&, base::span<const GURL> urls) {
        opened_urls.assign(urls.begin(), urls.end());
        return true;
      });

  base::test::TestFuture<bool> future;
  handler_->OpenUrlsInTabGroup("History Todo", {GURL("https://example.com/a")},
                               future.GetCallback());

  EXPECT_TRUE(future.Get());
  EXPECT_THAT(opened_urls, testing::ElementsAre(GURL("https://example.com/a")));
}

TEST_F(ContextHubPageHandlerTest,
       OpenUrlsInTabGroup_LaunchpadOnlyEnabled_Succeeds) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({launchpad::features::kLaunchpad},
                                {browser::context_hub::mojom::kAutoTodos,
                                 browser::context_hub::mojom::kTopics,
                                 browser::context_hub::mojom::kSmartSearch});

  std::vector<GURL> opened_urls;
  EXPECT_CALL(*mock_tab_provider_, OpenUrlsInTabGroup("History Task", _))
      .WillOnce([&](const std::string&, base::span<const GURL> urls) {
        opened_urls.assign(urls.begin(), urls.end());
        return true;
      });

  base::test::TestFuture<bool> future;
  handler_->OpenUrlsInTabGroup("History Task", {GURL("https://example.com/a")},
                               future.GetCallback());

  EXPECT_TRUE(future.Get());
  EXPECT_THAT(opened_urls, testing::ElementsAre(GURL("https://example.com/a")));
}

TEST_F(ContextHubPageHandlerTest, OpenTopic_TopicId) {
  auto topic =
      browser::context_hub::mojom::TopicIdOrUrl::NewTopicId("topic_123");
  EXPECT_CALL(*mock_tab_provider_, OpenTopic(testing::_))
      .WillOnce([](browser::context_hub::mojom::TopicIdOrUrlPtr arg) {
        ASSERT_TRUE(arg);
        ASSERT_TRUE(arg->is_topic_id());
        EXPECT_EQ(arg->get_topic_id(), "topic_123");
      });
  handler_->OpenTopic(std::move(topic));
}

TEST_F(ContextHubPageHandlerTest, OpenTopic_TopicUrl) {
  auto topic = browser::context_hub::mojom::TopicIdOrUrl::NewTopicUrl(
      GURL("chrome://context-hub/topic_details?id=topic_123"));
  EXPECT_CALL(*mock_tab_provider_, OpenTopic(testing::_))
      .WillOnce([](browser::context_hub::mojom::TopicIdOrUrlPtr arg) {
        ASSERT_TRUE(arg);
        ASSERT_TRUE(arg->is_topic_url());
        EXPECT_EQ(arg->get_topic_url(),
                  GURL("chrome://context-hub/topic_details?id=topic_123"));
      });
  handler_->OpenTopic(std::move(topic));
}

TEST_F(ContextHubPageHandlerTest, OpenTopic_DelegatesToTabProvider) {
  auto topic = browser::context_hub::mojom::TopicIdOrUrl::NewTopicId("123");
  EXPECT_CALL(*mock_tab_provider_, OpenTopic(_));
  handler_->OpenTopic(std::move(topic));
}

TEST_F(ContextHubPageHandlerTest, OpenTopic_TopicUrl_DelegatesToTabProvider) {
  auto topic = browser::context_hub::mojom::TopicIdOrUrl::NewTopicUrl(
      GURL("chrome://context-hub/topic_details?id=123"));
  EXPECT_CALL(*mock_tab_provider_, OpenTopic(_));
  handler_->OpenTopic(std::move(topic));
}

TEST_F(ContextHubPageHandlerTest,
       OpenTopic_TopicIdAndUrlsStayUpToDateWithGlic) {
  // Verifies that topic URLs handled by ContextHubPageHandler are accepted
  // by glic::IsContextHubTopicUrl.
  const GURL resolved_url = net::AppendQueryParameter(
      GURL(chrome::kChromeUIContextHubURL).Resolve("topic_details"), "id",
      "test-id");
  EXPECT_TRUE(glic::IsContextHubTopicUrl(resolved_url));

  const GURL kValidUrls[] = {
      GURL("chrome://context-hub/topic_details"),
      GURL("chrome://context-hub/topic_details?id=123"),
      GURL("chrome://context-hub/topic_details.html"),
      GURL("chrome://context-hub/topics"),
  };
  for (const GURL& url : kValidUrls) {
    EXPECT_TRUE(glic::IsContextHubTopicUrl(url));
  }
}

// Fixture for OpenGlicPanel. Unlike ContextHubPageHandlerTest, these tests
// need a WebContents that is discoverable as a tab, plus a mock
// GlicKeyedService installed on the profile, since OpenGlicPanel resolves the
// service through GlicKeyedService::Get().
class ContextHubPageHandlerGlicTest : public ChromeRenderViewHostTestHarness {
 protected:
  ContextHubPageHandlerGlicTest() {
    feature_list_.InitWithFeatures({browser::context_hub::mojom::kRecordReplay,
                                    ::features::kSkillsEnabled},
                                   {});
  }

  void SetUp() override {
    // GlicKeyedService is created eagerly along with the profile and reaches
    // for the global ProfileManager, so this has to exist before the harness
    // builds the profile.
    profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(profile_manager_->SetUp());

    LaunchpadServiceFactory::GetInstance();
    ChromeRenderViewHostTestHarness::SetUp();

    // Real tabs always carry a SessionTabHelper, and creating one keeps the
    // global session-ID counter advancing in step with the tab-handle counter
    // consumed by `mock_tab_`. Without it the two drift apart, which makes
    // ContextHubTabProviderDesktop's "is this a handle or a session ID?"
    // lookup resolve to the wrong tab in later tests in the same process.
    // See the note on ContextHubTabProviderDesktop::GetSessionIdForTabHandle.
    sessions::SessionTabHelper::CreateForWebContents(
        web_contents(), sessions::SessionTabHelper::DelegateLookup());

    handler_ = std::make_unique<ContextHubPageHandler>(
        page_.BindAndGetRemote(),
        mojo::PendingReceiver<browser::context_hub::mojom::PageHandler>(),
        profile(), web_contents(), std::make_unique<MockTabProvider>());

    // Resolve the service once, here, while Glic is still enabled. Tests that
    // exercise the disabled path still need a handle to set expectations on,
    // and the factory will not hand one out once enablement is revoked.
    mock_glic_service_ = static_cast<glic::MockGlicKeyedService*>(
        glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                           /*create=*/true));
    ASSERT_TRUE(mock_glic_service_);
  }

  void TearDown() override {
    handler_.reset();
    mock_glic_service_ = nullptr;
    // The profile, and with it the mock service holding a ProfileManager
    // pointer, must go away before the TestingProfileManager does.
    ChromeRenderViewHostTestHarness::TearDown();
    profile_manager_.reset();
  }

  // Substitutes the mock for the real Glic service. This has to happen as the
  // profile is built, since the service is created with it.
  std::unique_ptr<TestingProfile> CreateTestingProfile() override {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        PersonalContextServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              personal_context::MockPersonalContextService>();
        }));
    builder.AddTestingFactory(
        glic::GlicKeyedServiceFactory::GetInstance(),
        base::BindRepeating(
            &ContextHubPageHandlerGlicTest::CreateMockGlicService,
            base::Unretained(this)));
    builder.AddTestingFactory(
        OptimizationGuideKeyedServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<MockOptimizationGuideKeyedService>();
        }));
#if BUILDFLAG(IS_CHROMEOS)
    builder.AddTestingFactory(
        CrosSpeechRecognitionServiceFactory::GetInstanceForTest(),
        BrowserContextKeyedServiceFactory::TestingFactory());
#else
    builder.AddTestingFactory(
        SpeechRecognitionServiceFactory::GetInstanceForTest(),
        BrowserContextKeyedServiceFactory::TestingFactory());
#endif
    return builder.Build();
  }

  MockOptimizationGuideKeyedService* GetMockOptimizationGuideService() {
    return static_cast<MockOptimizationGuideKeyedService*>(
        OptimizationGuideKeyedServiceFactory::GetForProfile(profile()));
  }

  std::unique_ptr<KeyedService> CreateMockGlicService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    return std::make_unique<testing::NiceMock<glic::MockGlicKeyedService>>(
        profile, IdentityManagerFactory::GetForProfile(profile),
        profile_manager_->profile_manager(), &glic_profile_manager_,
        /*contextual_cueing_service=*/nullptr,
        /*actor_keyed_service=*/nullptr);
  }

  glic::MockGlicKeyedService* mock_glic_service() { return mock_glic_service_; }

  // Makes the page's WebContents resolvable as a tab. Without this there is
  // nothing to bind the side panel to and OpenGlicPanel bails out.
  void AttachWebContentsToTab() {
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                         &mock_tab_);
  }

  // Arranges for the next Invoke() to be recorded in `captured_options_`.
  void ExpectInvokeCapturingOptions() {
    EXPECT_CALL(*mock_glic_service(), Invoke(_))
        .WillOnce([this](glic::GlicInvokeOptions options) {
          captured_options_ = std::move(options);
          return base::WeakPtr<glic::GlicInstance>();
        });
  }

  // Arranges for the next 3-arg InvokeWithAutoSubmit() to be recorded in
  // `captured_options_` and `captured_auto_submit_options_`.
  void ExpectInvokeWithAutoSubmitCapturingOptions() {
    EXPECT_CALL(
        *mock_glic_service(),
        InvokeWithAutoSubmit(
            _, _, testing::Matcher<glic::GlicInvokeWithAutoSubmitOptions>(_)))
        .WillOnce(
            [this](glic::InvokeWithAutoSubmitPasskey,
                   glic::GlicInvokeOptions options,
                   glic::GlicInvokeWithAutoSubmitOptions auto_submit_options) {
              captured_options_ = std::move(options);
              captured_auto_submit_options_ = std::move(auto_submit_options);
              return showing_instance_.GetWeakPtr();
            });
  }

  // Reports an already-open panel bound to this tab.
  void SimulatePanelAlreadyShowing() {
    ON_CALL(showing_instance_, IsShowing())
        .WillByDefault(testing::Return(true));
    ON_CALL(*mock_glic_service(), GetInstanceForTab(_))
        .WillByDefault(testing::Return(&showing_instance_));
  }

  void RecordSampleAction() {
    SkillRecordingService* service =
        SkillRecordingServiceFactory::GetForProfile(profile());
    ASSERT_NE(service, nullptr);
    service->StartRecording();
    service->CaptureAction(
        browser::context_hub::mojom::SkillRecordingActionType::kLeftClick,
        "Step 1: Click Submit");
    service->StopRecording();
  }

  void ExpectMesSkillResponse(std::string_view response_text) {
    optimization_guide::proto::ContextHubResponse response;
    response.mutable_memory_bank_chat_response()->set_text_response(
        response_text);

    EXPECT_CALL(
        *GetMockOptimizationGuideService(),
        ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kContextHub,
                     _, _, _))
        .WillOnce(RunOnceCallback<3>(
            optimization_guide::OptimizationGuideModelExecutionResult(
                base::ok(optimization_guide::AnyWrapProto(response)), nullptr),
            nullptr));
  }

  base::test::ScopedFeatureList feature_list_;
  // Constructed by default so that most tests exercise the enabled path. Tests
  // covering the disabled path reset it.
  std::optional<glic::GlicEnabling::ScopedBypassEnablementChecksForTesting>
      scoped_glic_bypass_{std::in_place};
  tabs::MockTabInterface mock_tab_;
  testing::NiceMock<glic::MockGlicInstance> showing_instance_;
  MockPage page_;
  std::unique_ptr<ContextHubPageHandler> handler_;
  std::optional<glic::GlicInvokeOptions> captured_options_;
  std::optional<glic::GlicInvokeWithAutoSubmitOptions>
      captured_auto_submit_options_;

 private:
  std::unique_ptr<TestingProfileManager> profile_manager_;
  glic::GlicProfileManager glic_profile_manager_;
  raw_ptr<glic::MockGlicKeyedService> mock_glic_service_ = nullptr;
};

TEST_F(ContextHubPageHandlerGlicTest, ForwardsPromptsAsSuggestionChips) {
  AttachWebContentsToTab();
  ExpectInvokeCapturingOptions();

  handler_->OpenGlicPanel({"Catch me up on Topic", "What should I do next?",
                           "Summarize what I've read"});

  ASSERT_TRUE(captured_options_.has_value());
  EXPECT_THAT(
      captured_options_->prompts,
      testing::ElementsAre("Catch me up on Topic", "What should I do next?",
                           "Summarize what I've read"));
  EXPECT_EQ(captured_options_->GetInvocationSource(),
            glic::mojom::InvocationSource::kContextHubTopics);
  // Asks the web client to show the page's own prompts instead of the generic
  // Zero State Suggestions. This only checks the request; the web client
  // doesn't honor it yet (crbug.com/567878517).
  EXPECT_TRUE(captured_options_->disable_zss);
}

TEST_F(ContextHubPageHandlerGlicTest, CapsPromptsAtThree) {
  AttachWebContentsToTab();
  ExpectInvokeCapturingOptions();

  // The renderer is not trusted to respect the cap.
  handler_->OpenGlicPanel({"one", "two", "three", "four", "five"});

  ASSERT_TRUE(captured_options_.has_value());
  EXPECT_THAT(captured_options_->prompts,
              testing::ElementsAre("one", "two", "three"));
}

TEST_F(ContextHubPageHandlerGlicTest, KeepsZeroStateSuggestionsWhenNoPrompts) {
  AttachWebContentsToTab();
  ExpectInvokeCapturingOptions();

  // A topic with no title yields no suggestions; ZSS should fill the gap
  // rather than leaving the panel with nothing to offer.
  handler_->OpenGlicPanel({});

  ASSERT_TRUE(captured_options_.has_value());
  EXPECT_THAT(captured_options_->prompts, IsEmpty());
  EXPECT_FALSE(captured_options_->disable_zss);
}

TEST_F(ContextHubPageHandlerGlicTest, KeepsZeroStateSuggestionsWithOnePrompt) {
  AttachWebContentsToTab();
  ExpectInvokeCapturingOptions();

  // A single prompt is too few to replace ZSS, so ZSS stays on alongside it.
  handler_->OpenGlicPanel({"Catch me up on Topic"});

  ASSERT_TRUE(captured_options_.has_value());
  EXPECT_THAT(captured_options_->prompts,
              testing::ElementsAre("Catch me up on Topic"));
  EXPECT_FALSE(captured_options_->disable_zss);
}

TEST_F(ContextHubPageHandlerGlicTest,
       DisablesZeroStateSuggestionsWithTwoPrompts) {
  AttachWebContentsToTab();
  ExpectInvokeCapturingOptions();

  handler_->OpenGlicPanel({"Catch me up on Topic", "What should I do next?"});

  ASSERT_TRUE(captured_options_.has_value());
  EXPECT_TRUE(captured_options_->disable_zss);
}

TEST_F(ContextHubPageHandlerGlicTest, FocusesPanelWhenNotAlreadyShowing) {
  AttachWebContentsToTab();
  ExpectInvokeCapturingOptions();

  handler_->OpenGlicPanel({"Catch me up on Topic"});

  ASSERT_TRUE(captured_options_.has_value());
  EXPECT_TRUE(captured_options_->focus_on_show);
  EXPECT_FALSE(captured_options_->supersede_if_in_progress);
  EXPECT_TRUE(captured_options_->wait_for_panel_open);
}

TEST_F(ContextHubPageHandlerGlicTest,
       RefreshesWithoutStealingFocusWhenAlreadyShowing) {
  AttachWebContentsToTab();
  SimulatePanelAlreadyShowing();
  ExpectInvokeCapturingOptions();

  handler_->OpenGlicPanel({"Catch me up on Topic"});

  ASSERT_TRUE(captured_options_.has_value());
  // The prompts are still sent, but the user is already looking at the panel,
  // so the topic page keeps focus.
  EXPECT_THAT(captured_options_->prompts,
              testing::ElementsAre("Catch me up on Topic"));
  EXPECT_FALSE(captured_options_->focus_on_show);
  EXPECT_TRUE(captured_options_->supersede_if_in_progress);
  EXPECT_FALSE(captured_options_->wait_for_panel_open);
}

TEST_F(ContextHubPageHandlerGlicTest, ExtendsTimeoutWhenFreNotCompleted) {
  AttachWebContentsToTab();
  glic::SetFRECompletion(profile(), glic::prefs::FreStatus::kNotStarted);
  ExpectInvokeCapturingOptions();

  handler_->OpenGlicPanel({"Catch me up on Topic"});

  ASSERT_TRUE(captured_options_.has_value());
  // The default one minute watchdog is not enough time to read and accept the
  // consent screen rendered inside the panel.
  EXPECT_EQ(captured_options_->timeout, base::Minutes(5));
}

TEST_F(ContextHubPageHandlerGlicTest, UsesDefaultTimeoutWhenFreCompleted) {
  AttachWebContentsToTab();
  glic::SetFRECompletion(profile(), glic::prefs::FreStatus::kCompleted);
  ExpectInvokeCapturingOptions();

  handler_->OpenGlicPanel({"Catch me up on Topic"});

  ASSERT_TRUE(captured_options_.has_value());
  EXPECT_FALSE(captured_options_->timeout.has_value());
}

TEST_F(ContextHubPageHandlerGlicTest, NoOpWhenGlicDisabledForProfile) {
  AttachWebContentsToTab();
  scoped_glic_bypass_.reset();

  EXPECT_CALL(*mock_glic_service(), Invoke(_)).Times(0);

  handler_->OpenGlicPanel({"Catch me up on Topic"});
}

TEST_F(ContextHubPageHandlerGlicTest, NoOpWhenNotHostedInTab) {
  // The WebUI may be hosted outside a tab (e.g. in a dialog), so
  // AttachWebContentsToTab() is deliberately not called here.
  EXPECT_CALL(*mock_glic_service(), Invoke(_)).Times(0);

  handler_->OpenGlicPanel({"Catch me up on Topic"});
}

TEST_F(ContextHubPageHandlerGlicTest, RunTodoTaskInvokesGlicWithAutoSubmit) {
  AttachWebContentsToTab();
  ExpectInvokeWithAutoSubmitCapturingOptions();

  base::test::TestFuture<bool> future;
  handler_->RunTodoTask(
      "Perform the following task: Reply to Alice\nDetails: Confirm Q3 roadmap",
      future.GetCallback());
  EXPECT_TRUE(future.Get());

  ASSERT_TRUE(captured_options_.has_value());
  EXPECT_EQ(captured_options_->GetInvocationSource(),
            glic::mojom::InvocationSource::kContextHubAutoTodos);
  EXPECT_THAT(
      captured_options_->prompts,
      testing::ElementsAre("Perform the following task: Reply to Alice\n"
                           "Details: Confirm Q3 roadmap"));
  EXPECT_EQ(captured_options_->feature_mode,
            glic::mojom::FeatureMode::kActuation);
  EXPECT_THAT(captured_options_->target.actuation_target,
              ::testing::VariantWith<glic::mojom::ActuationTarget>(
                  glic::mojom::ActuationTarget::kAgentDecides));
  EXPECT_TRUE(std::holds_alternative<glic::NewConversation>(
      captured_options_->target.conversation));
  EXPECT_TRUE(std::holds_alternative<glic::DefaultSurface>(
      captured_options_->target.surface));

  ASSERT_TRUE(captured_auto_submit_options_.has_value());
  EXPECT_TRUE(captured_auto_submit_options_->show_panel);
}

TEST_F(ContextHubPageHandlerGlicTest, RunTodoTaskFailsWhenPromptEmpty) {
  AttachWebContentsToTab();
  EXPECT_CALL(
      *mock_glic_service(),
      InvokeWithAutoSubmit(
          _, _, testing::Matcher<glic::GlicInvokeWithAutoSubmitOptions>(_)))
      .Times(0);

  base::test::TestFuture<bool> future;
  handler_->RunTodoTask("", future.GetCallback());
  EXPECT_FALSE(future.Get());
}

TEST_F(ContextHubPageHandlerGlicTest,
       RunTodoTaskFailsWhenGlicDisabledForProfile) {
  AttachWebContentsToTab();
  scoped_glic_bypass_.reset();

  EXPECT_CALL(
      *mock_glic_service(),
      InvokeWithAutoSubmit(
          _, _, testing::Matcher<glic::GlicInvokeWithAutoSubmitOptions>(_)))
      .Times(0);

  base::test::TestFuture<bool> future;
  handler_->RunTodoTask("Task: Reply to Alice", future.GetCallback());
  EXPECT_FALSE(future.Get());
}

TEST_F(ContextHubPageHandlerGlicTest, RunTodoTaskFailsWhenNotHostedInTab) {
  EXPECT_CALL(
      *mock_glic_service(),
      InvokeWithAutoSubmit(
          _, _, testing::Matcher<glic::GlicInvokeWithAutoSubmitOptions>(_)))
      .Times(0);

  base::test::TestFuture<bool> future;
  handler_->RunTodoTask("Task: Reply to Alice", future.GetCallback());
  EXPECT_FALSE(future.Get());
}

class ContextHubPageHandlerGlicLaunchpadTest
    : public ContextHubPageHandlerGlicTest {
 private:
  base::test::ScopedFeatureList feature_list_{launchpad::features::kLaunchpad};
};

TEST_F(ContextHubPageHandlerGlicLaunchpadTest,
       RunTodoTaskDelegatesToLaunchpadServiceWhenEnabled) {
  ASSERT_NE(LaunchpadServiceFactory::GetForProfile(profile()), nullptr);

  AttachWebContentsToTab();
  ExpectInvokeWithAutoSubmitCapturingOptions();

  base::test::TestFuture<bool> future;
  handler_->RunTodoTask("Book apartment tour https://example.com/a",
                        future.GetCallback());
  EXPECT_TRUE(future.Get());

  ASSERT_TRUE(captured_options_.has_value());
  EXPECT_EQ(captured_options_->GetInvocationSource(),
            glic::mojom::InvocationSource::kContextHubAutoTodos);
  EXPECT_THAT(
      captured_options_->prompts,
      testing::ElementsAre("Book apartment tour https://example.com/a"));
  EXPECT_EQ(captured_options_->feature_mode,
            glic::mojom::FeatureMode::kActuation);
  EXPECT_THAT(captured_options_->target.actuation_target,
              ::testing::VariantWith<glic::mojom::ActuationTarget>(
                  glic::mojom::ActuationTarget::kAgentDecides));
  EXPECT_TRUE(std::holds_alternative<glic::NewConversation>(
      captured_options_->target.conversation));
  EXPECT_TRUE(std::holds_alternative<glic::DefaultSurface>(
      captured_options_->target.surface));

  ASSERT_TRUE(captured_auto_submit_options_.has_value());
  EXPECT_TRUE(captured_auto_submit_options_->show_panel);
}

TEST_F(ContextHubPageHandlerTest, OpenContextHubPage_Success) {
  base::test::TestFuture<void> future;
  handler_->OpenContextHubPage(future.GetCallback());
  EXPECT_TRUE(future.Wait());
}

TEST_F(ContextHubPageHandlerTest, OpenWebUrl_Success) {
  base::test::TestFuture<void> future;
  handler_->OpenWebUrl(GURL("https://example.com"), future.GetCallback());
  EXPECT_TRUE(future.Wait());
}

TEST_F(ContextHubPageHandlerTest, GetBrowseMemoryBanksShortcut_EmptyByDefault) {
  base::test::TestFuture<const std::string&> future;
  handler_->GetBrowseMemoryBanksShortcut(future.GetCallback());
  EXPECT_EQ("", future.Get());
}

TEST_F(ContextHubPageHandlerTest,
       GetSuggestedBrowseMemoryBanksShortcut_ReturnsValidUnsetSuggestion) {
  base::test::TestFuture<const std::string&, const std::string&> future;
  handler_->GetSuggestedBrowseMemoryBanksShortcut(future.GetCallback());

  const ui::Accelerator suggested =
      context_hub::GetSuggestedBrowseMemoryBanksShortcut();
  EXPECT_EQ(ui::Command::AcceleratorToString(suggested), future.Get<0>());
  EXPECT_EQ(base::UTF16ToUTF8(suggested.GetShortcutText()), future.Get<1>());
  EXPECT_FALSE(future.Get<0>().empty());

  // Suggesting a shortcut never sets it.
  EXPECT_EQ("", profile_.GetPrefs()->GetString(
                    context_hub::prefs::kContextHubBrowseMemoryBanksShortcut));

  // The suggestion can be applied as is.
  base::test::TestFuture<browser::context_hub::mojom::MemoryBanksShortcutStatus>
      set_future;
  handler_->SetBrowseMemoryBanksShortcut(future.Get<0>(),
                                         set_future.GetCallback());
  EXPECT_EQ(browser::context_hub::mojom::MemoryBanksShortcutStatus::kValid,
            set_future.Get());
}

TEST_F(ContextHubPageHandlerTest, SetBrowseMemoryBanksShortcut_Success) {
  // Ctrl+Shift+K (Command+Shift+K on macOS), which no built-in shortcut uses.
  const ui::Accelerator accelerator(
      ui::VKEY_K, ui::EF_PLATFORM_ACCELERATOR | ui::EF_SHIFT_DOWN);
  const std::string expected_display_text =
      base::UTF16ToUTF8(accelerator.GetShortcutText());

  base::test::TestFuture<browser::context_hub::mojom::MemoryBanksShortcutStatus>
      set_future;
  handler_->SetBrowseMemoryBanksShortcut(
      ui::Command::AcceleratorToString(accelerator), set_future.GetCallback());
  EXPECT_EQ(browser::context_hub::mojom::MemoryBanksShortcutStatus::kValid,
            set_future.Get());
  EXPECT_EQ(ui::Command::AcceleratorToString(accelerator),
            profile_.GetPrefs()->GetString(
                context_hub::prefs::kContextHubBrowseMemoryBanksShortcut));

  base::test::TestFuture<const std::string&> get_future;
  handler_->GetBrowseMemoryBanksShortcut(get_future.GetCallback());
  EXPECT_EQ(expected_display_text, get_future.Get());
}

TEST_F(ContextHubPageHandlerTest,
       SetBrowseMemoryBanksShortcut_EmptyClearsShortcut) {
  profile_.GetPrefs()->SetString(
      context_hub::prefs::kContextHubBrowseMemoryBanksShortcut,
      ui::Command::AcceleratorToString(ui::Accelerator(
          ui::VKEY_K, ui::EF_PLATFORM_ACCELERATOR | ui::EF_SHIFT_DOWN)));

  base::test::TestFuture<browser::context_hub::mojom::MemoryBanksShortcutStatus>
      future;
  handler_->SetBrowseMemoryBanksShortcut("", future.GetCallback());
  EXPECT_EQ(browser::context_hub::mojom::MemoryBanksShortcutStatus::kValid,
            future.Get());
  EXPECT_EQ("", profile_.GetPrefs()->GetString(
                    context_hub::prefs::kContextHubBrowseMemoryBanksShortcut));
}

TEST_F(ContextHubPageHandlerTest, SetBrowseMemoryBanksShortcut_RejectsInvalid) {
  base::test::TestFuture<browser::context_hub::mojom::MemoryBanksShortcutStatus>
      future;
  handler_->SetBrowseMemoryBanksShortcut("K", future.GetCallback());
  EXPECT_EQ(browser::context_hub::mojom::MemoryBanksShortcutStatus::kInvalid,
            future.Get());
  EXPECT_EQ("", profile_.GetPrefs()->GetString(
                    context_hub::prefs::kContextHubBrowseMemoryBanksShortcut));
}

TEST_F(ContextHubPageHandlerTest,
       SetBrowseMemoryBanksShortcut_RejectsConflict) {
  base::test::TestFuture<browser::context_hub::mojom::MemoryBanksShortcutStatus>
      future;
  // Ctrl+Shift+M (Command+Shift+M on macOS) opens the profile menu.
  handler_->SetBrowseMemoryBanksShortcut(
      ui::Command::AcceleratorToString(ui::Accelerator(
          ui::VKEY_M, ui::EF_PLATFORM_ACCELERATOR | ui::EF_SHIFT_DOWN)),
      future.GetCallback());
  EXPECT_EQ(browser::context_hub::mojom::MemoryBanksShortcutStatus::
                kConflictsWithBrowserShortcut,
            future.Get());
  EXPECT_EQ("", profile_.GetPrefs()->GetString(
                    context_hub::prefs::kContextHubBrowseMemoryBanksShortcut));
}

TEST_F(ContextHubPageHandlerTest,
       SetBrowseMemoryBanksShortcut_RejectsDisallowedModifiers) {
#if BUILDFLAG(IS_MAC)
  // Option without Command or Control is used to type special characters.
  constexpr char kShortcut[] = "Alt+K";
#else
  // Ctrl+Alt is the same as AltGr on international keyboard layouts.
  constexpr char kShortcut[] = "Ctrl+Alt+K";
#endif
  base::test::TestFuture<browser::context_hub::mojom::MemoryBanksShortcutStatus>
      future;
  handler_->SetBrowseMemoryBanksShortcut(kShortcut, future.GetCallback());
  EXPECT_EQ(browser::context_hub::mojom::MemoryBanksShortcutStatus::
                kDisallowedModifiers,
            future.Get());
  EXPECT_EQ("", profile_.GetPrefs()->GetString(
                    context_hub::prefs::kContextHubBrowseMemoryBanksShortcut));
}

TEST_F(ContextHubPageHandlerTest, OpenWebUrl_InvalidUrlReportsBadMessage) {
  MockPage page;
  mojo::Remote<browser::context_hub::mojom::PageHandler> remote;
  ContextHubPageHandler handler(page.BindAndGetRemote(),
                                remote.BindNewPipeAndPassReceiver(), &profile_,
                                nullptr, nullptr);

  mojo::test::BadMessageObserver bad_message_observer;
  remote->OpenWebUrl(GURL("not-a-valid-url"), base::DoNothing());
  EXPECT_EQ("Invalid or disallowed URL scheme in OpenWebUrl",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(ContextHubPageHandlerTest,
       OpenWebUrl_DisallowedSchemesReportBadMessage) {
  for (const char* disallowed_url : {
           "chrome://settings",
           "chrome://flags",
           "file:///etc/passwd",
           "javascript:alert(1)",
           "data:text/html,bad",
           "about:blank",
       }) {
    MockPage page;
    mojo::Remote<browser::context_hub::mojom::PageHandler> remote;
    ContextHubPageHandler handler(page.BindAndGetRemote(),
                                  remote.BindNewPipeAndPassReceiver(),
                                  &profile_, nullptr, nullptr);

    mojo::test::BadMessageObserver bad_message_observer;
    remote->OpenWebUrl(GURL(disallowed_url), base::DoNothing());
    EXPECT_EQ("Invalid or disallowed URL scheme in OpenWebUrl",
              bad_message_observer.WaitForBadMessage());
  }
}

TEST_F(ContextHubPageHandlerTest, CopyAttachmentsToClipboard_SingleFile) {
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> files;
  auto f = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f->filename = "Itinerary.md";
  f->content = "# Itinerary\n• Flight details\n• Hotel check-in";
  files.push_back(std::move(f));

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      future;
  handler_->CopyAttachmentsToClipboard(std::move(files), future.GetCallback());
  EXPECT_EQ(
      future.Get(),
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus::kSuccess);

  base::test::TestFuture<std::vector<ui::FileInfo>> read_future;
  ui::Clipboard::GetForCurrentThread()->ReadFilenames(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      read_future.GetCallback());
  const auto& result_files = read_future.Get();
  ASSERT_EQ(result_files.size(), 1u);
  EXPECT_EQ(result_files[0].path.BaseName().AsUTF8Unsafe(), "Itinerary.md");

  std::string file_content;
  ASSERT_TRUE(base::ReadFileToString(result_files[0].path, &file_content));
  EXPECT_EQ(file_content, "# Itinerary\n• Flight details\n• Hotel check-in");
}

TEST_F(ContextHubPageHandlerTest, CopyAttachmentsToClipboard_SanitizeFilename) {
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> files;
  auto f = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  // Test sanitizing invalid filename characters and adding .md extension.
  f->filename = "Invalid/File:Name*?<>|";
  f->content = "# Content";
  files.push_back(std::move(f));

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      future;
  handler_->CopyAttachmentsToClipboard(std::move(files), future.GetCallback());
  EXPECT_EQ(
      future.Get(),
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus::kSuccess);

  base::test::TestFuture<std::vector<ui::FileInfo>> read_future;
  ui::Clipboard::GetForCurrentThread()->ReadFilenames(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      read_future.GetCallback());
  const auto& result_files = read_future.Get();
  ASSERT_EQ(result_files.size(), 1u);
  EXPECT_EQ(result_files[0].path.BaseName().AsUTF8Unsafe(),
            "Invalid_File_Name_____.md");

  std::string file_content;
  ASSERT_TRUE(base::ReadFileToString(result_files[0].path, &file_content));
  EXPECT_EQ(file_content, "# Content");
}

TEST_F(ContextHubPageHandlerTest,
       CopyAttachmentsToClipboard_SanitizeFilename_InternationalUtf8) {
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> files;
  auto f1 = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f1->filename = "Itinéraire_2026";
  f1->content = "# Voyage à Paris";
  files.push_back(std::move(f1));

  auto f2 = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f2->filename = "旅行計画.md";
  f2->content = "# 東京旅行";
  files.push_back(std::move(f2));

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      future;
  handler_->CopyAttachmentsToClipboard(std::move(files), future.GetCallback());
  EXPECT_EQ(
      future.Get(),
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus::kSuccess);

  base::test::TestFuture<std::vector<ui::FileInfo>> read_future;
  ui::Clipboard::GetForCurrentThread()->ReadFilenames(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      read_future.GetCallback());
  const auto& result_files = read_future.Get();
  ASSERT_EQ(result_files.size(), 2u);
  EXPECT_EQ(result_files[0].path.BaseName().AsUTF8Unsafe(),
            "Itinéraire_2026.md");
  EXPECT_EQ(result_files[1].path.BaseName().AsUTF8Unsafe(), "旅行計画.md");

  std::string content1;
  ASSERT_TRUE(base::ReadFileToString(result_files[0].path, &content1));
  EXPECT_EQ(content1, "# Voyage à Paris");

  std::string content2;
  ASSERT_TRUE(base::ReadFileToString(result_files[1].path, &content2));
  EXPECT_EQ(content2, "# 東京旅行");
}

TEST_F(ContextHubPageHandlerTest, CopyAttachmentsToClipboard_MultiFile) {
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> files;
  auto f1 = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f1->filename = "Trip.md";
  f1->content = "# Trip Content";
  files.push_back(std::move(f1));

  auto f2 = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f2->filename = "Hotel.md";
  f2->content = "# Hotel Booking";
  files.push_back(std::move(f2));

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      future;
  handler_->CopyAttachmentsToClipboard(std::move(files), future.GetCallback());
  EXPECT_EQ(
      future.Get(),
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus::kSuccess);

  base::test::TestFuture<std::vector<ui::FileInfo>> read_future;
  ui::Clipboard::GetForCurrentThread()->ReadFilenames(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      read_future.GetCallback());
  const auto& result_files = read_future.Get();
  ASSERT_EQ(result_files.size(), 2u);
  EXPECT_EQ(result_files[0].path.BaseName().AsUTF8Unsafe(), "Trip.md");
  EXPECT_EQ(result_files[1].path.BaseName().AsUTF8Unsafe(), "Hotel.md");

  std::string content1, content2;
  ASSERT_TRUE(base::ReadFileToString(result_files[0].path, &content1));
  EXPECT_EQ(content1, "# Trip Content");
  ASSERT_TRUE(base::ReadFileToString(result_files[1].path, &content2));
  EXPECT_EQ(content2, "# Hotel Booking");
}

TEST_F(ContextHubPageHandlerTest, CopyAttachmentsToClipboard_DuplicateNames) {
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> files;
  auto f1 = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f1->filename = "Notes.md";
  f1->content = "# First Note";
  files.push_back(std::move(f1));

  auto f2 = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f2->filename = "Notes.md";
  f2->content = "# Second Note";
  files.push_back(std::move(f2));

  auto f3 = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f3->filename = "Notes.MD";
  f3->content = "# Third Note";
  files.push_back(std::move(f3));

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      future;
  handler_->CopyAttachmentsToClipboard(std::move(files), future.GetCallback());
  EXPECT_EQ(
      future.Get(),
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus::kSuccess);

  base::test::TestFuture<std::vector<ui::FileInfo>> read_future;
  ui::Clipboard::GetForCurrentThread()->ReadFilenames(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      read_future.GetCallback());
  const auto& result_files = read_future.Get();
  ASSERT_EQ(result_files.size(), 3u);
  EXPECT_EQ(result_files[0].path.BaseName().AsUTF8Unsafe(), "Notes.md");
  EXPECT_EQ(result_files[1].path.BaseName().AsUTF8Unsafe(), "Notes_2.md");
  EXPECT_EQ(result_files[2].path.BaseName().AsUTF8Unsafe(), "Notes_3.md");

  std::string content1, content2, content3;
  ASSERT_TRUE(base::ReadFileToString(result_files[0].path, &content1));
  EXPECT_EQ(content1, "# First Note");
  ASSERT_TRUE(base::ReadFileToString(result_files[1].path, &content2));
  EXPECT_EQ(content2, "# Second Note");
  ASSERT_TRUE(base::ReadFileToString(result_files[2].path, &content3));
  EXPECT_EQ(content3, "# Third Note");
}

TEST_F(ContextHubPageHandlerTest,
       CopyAttachmentsToClipboard_CaseInsensitiveDuplicateNames) {
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> files;
  auto f1 = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f1->filename = "Summary.md";
  f1->content = "# Title 1";
  files.push_back(std::move(f1));

  auto f2 = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f2->filename = "SUMMARY.md";
  f2->content = "# Title 2";
  files.push_back(std::move(f2));

  auto f3 = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f3->filename = "summary.md";
  f3->content = "# Title 3";
  files.push_back(std::move(f3));

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      future;
  handler_->CopyAttachmentsToClipboard(std::move(files), future.GetCallback());
  EXPECT_EQ(
      future.Get(),
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus::kSuccess);

  base::test::TestFuture<std::vector<ui::FileInfo>> read_future;
  ui::Clipboard::GetForCurrentThread()->ReadFilenames(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      read_future.GetCallback());
  const auto& result_files = read_future.Get();
  ASSERT_EQ(result_files.size(), 3u);
  EXPECT_EQ(result_files[0].path.BaseName().AsUTF8Unsafe(), "Summary.md");
  EXPECT_EQ(result_files[1].path.BaseName().AsUTF8Unsafe(), "SUMMARY_2.md");
  EXPECT_EQ(result_files[2].path.BaseName().AsUTF8Unsafe(), "summary_3.md");
  EXPECT_TRUE(base::PathExists(result_files[0].path));
  EXPECT_TRUE(base::PathExists(result_files[1].path));
  EXPECT_TRUE(base::PathExists(result_files[2].path));
}

TEST_F(ContextHubPageHandlerTest,
       CopyAttachmentsToClipboard_EmptyListReportsBadMessage) {
  MockPage page;
  mojo::Remote<browser::context_hub::mojom::PageHandler> remote;
  ContextHubPageHandler handler(page.BindAndGetRemote(),
                                remote.BindNewPipeAndPassReceiver(), &profile_,
                                nullptr, nullptr);

  mojo::test::BadMessageObserver bad_message_observer;
  remote->CopyAttachmentsToClipboard({}, base::DoNothing());
  EXPECT_EQ("Invalid files count in CopyAttachmentsToClipboard",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(ContextHubPageHandlerTest,
       CopyAttachmentsToClipboard_ExceedsMaxFilesReportsBadMessage) {
  MockPage page;
  mojo::Remote<browser::context_hub::mojom::PageHandler> remote;
  ContextHubPageHandler handler(page.BindAndGetRemote(),
                                remote.BindNewPipeAndPassReceiver(), &profile_,
                                nullptr, nullptr);

  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> files;
  for (int i = 0; i < 11; ++i) {
    auto f = browser::context_hub::mojom::MemoryBankFileAttachment::New();
    f->filename = base::StringPrintf("File_%d.md", i);
    f->content = "content";
    files.push_back(std::move(f));
  }

  mojo::test::BadMessageObserver bad_message_observer;
  remote->CopyAttachmentsToClipboard(std::move(files), base::DoNothing());
  EXPECT_EQ("Invalid files count in CopyAttachmentsToClipboard",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(ContextHubPageHandlerTest,
       CopyAttachmentsToClipboard_InvalidUtf8ReportsBadMessage) {
  MockPage page;
  mojo::Remote<browser::context_hub::mojom::PageHandler> remote;
  ContextHubPageHandler handler(page.BindAndGetRemote(),
                                remote.BindNewPipeAndPassReceiver(), &profile_,
                                nullptr, nullptr);

  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> files;
  auto f = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f->filename = "valid.md";
  f->content = "\x80\x81\x82";  // Invalid UTF-8 sequence.
  files.push_back(std::move(f));

  mojo::test::BadMessageObserver bad_message_observer;
  remote->CopyAttachmentsToClipboard(std::move(files), base::DoNothing());
  EXPECT_EQ("Invalid UTF-8 in CopyAttachmentsToClipboard",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(ContextHubPageHandlerTest,
       CopyAttachmentsToClipboard_OversizedFilenameReturnsInvalidInput) {
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> files;
  auto f = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f->filename = std::string(300, 'a') + ".md";
  f->content = "Short content";
  files.push_back(std::move(f));

  // A long title is legitimate user data, so the batch is refused without
  // terminating the renderer.
  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      future;
  handler_->CopyAttachmentsToClipboard(std::move(files), future.GetCallback());
  EXPECT_EQ(future.Get(), browser::context_hub::mojom::
                              CopyAttachmentsToClipboardStatus::kInvalidInput);
}

TEST_F(ContextHubPageHandlerTest,
       CopyAttachmentsToClipboard_OversizedContentReturnsInvalidInput) {
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> files;
  auto f = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f->filename = "Oversized.md";
  constexpr size_t kTargetSize = 10 * 1024 * 1024;
  f->content = std::string(kTargetSize + 1, 'a');
  files.push_back(std::move(f));

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      future;
  handler_->CopyAttachmentsToClipboard(std::move(files), future.GetCallback());
  EXPECT_EQ(future.Get(), browser::context_hub::mojom::
                              CopyAttachmentsToClipboardStatus::kInvalidInput);
}

TEST_F(ContextHubPageHandlerTest,
       CopyAttachmentsToClipboard_AggregateContentLimitReturnsInvalidInput) {
  // Each file is individually within the per-file limit, but together they
  // exceed the aggregate budget that bounds UI thread UTF-8 validation.
  constexpr size_t kPerFileSize = 6 * 1024 * 1024;
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> files;
  for (int i = 0; i < 2; ++i) {
    auto f = browser::context_hub::mojom::MemoryBankFileAttachment::New();
    f->filename = base::StringPrintf("Large%d.md", i);
    f->content = std::string(kPerFileSize, 'a');
    files.push_back(std::move(f));
  }

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      future;
  handler_->CopyAttachmentsToClipboard(std::move(files), future.GetCallback());
  EXPECT_EQ(future.Get(), browser::context_hub::mojom::
                              CopyAttachmentsToClipboardStatus::kInvalidInput);
}

TEST_F(ContextHubPageHandlerTest,
       CopyAttachmentsToClipboard_AtAggregateContentLimitSucceeds) {
  // Exactly at the aggregate budget: must still be copied in full.
  constexpr size_t kPerFileSize = 5 * 1024 * 1024;
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> files;
  for (int i = 0; i < 2; ++i) {
    auto f = browser::context_hub::mojom::MemoryBankFileAttachment::New();
    f->filename = base::StringPrintf("Large%d.md", i);
    f->content = std::string(kPerFileSize, 'a');
    files.push_back(std::move(f));
  }

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      future;
  handler_->CopyAttachmentsToClipboard(std::move(files), future.GetCallback());
  EXPECT_EQ(
      future.Get(),
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus::kSuccess);

  base::test::TestFuture<std::vector<ui::FileInfo>> read_future;
  ui::Clipboard::GetForCurrentThread()->ReadFilenames(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      read_future.GetCallback());
  EXPECT_EQ(read_future.Get().size(), 2u);
}

TEST_F(ContextHubPageHandlerTest,
       CopyAttachmentsToClipboard_UniqueSubdirectoriesAndPersistence) {
  // Batch 1: Write initial file.
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> batch1;
  auto f1 = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f1->filename = "OldNote.md";
  f1->content = "Old content";
  batch1.push_back(std::move(f1));

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      future1;
  handler_->CopyAttachmentsToClipboard(std::move(batch1),
                                       future1.GetCallback());
  EXPECT_EQ(
      future1.Get(),
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus::kSuccess);

  base::test::TestFuture<std::vector<ui::FileInfo>> read_future1;
  ui::Clipboard::GetForCurrentThread()->ReadFilenames(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      read_future1.GetCallback());
  const auto& files1 = read_future1.Get();
  ASSERT_EQ(files1.size(), 1u);
  base::FilePath old_path = files1[0].path;
  EXPECT_TRUE(base::PathExists(old_path));

  // Batch 2: Write a new file.
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> batch2;
  auto f2 = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f2->filename = "NewNote.md";
  f2->content = "New content";
  batch2.push_back(std::move(f2));

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      future2;
  handler_->CopyAttachmentsToClipboard(std::move(batch2),
                                       future2.GetCallback());
  EXPECT_EQ(
      future2.Get(),
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus::kSuccess);

  base::test::TestFuture<std::vector<ui::FileInfo>> read_future2;
  ui::Clipboard::GetForCurrentThread()->ReadFilenames(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      read_future2.GetCallback());
  const auto& files2 = read_future2.Get();
  ASSERT_EQ(files2.size(), 1u);
  EXPECT_EQ(files2[0].path.BaseName().AsUTF8Unsafe(), "NewNote.md");
  EXPECT_TRUE(base::PathExists(files2[0].path));

  // Persistence: The old file must still exist on disk (not wiped immediately).
  EXPECT_TRUE(base::PathExists(old_path));

  // Isolation: Each batch must be staged in a distinct transactional
  // subdirectory.
  EXPECT_NE(files1[0].path.DirName(), files2[0].path.DirName());
}

TEST_F(ContextHubPageHandlerTest, CopyAttachmentsToClipboard_PrunesOldBatches) {
  // Stage an initial batch.
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr>
      stale_batch;
  auto stale_attachment =
      browser::context_hub::mojom::MemoryBankFileAttachment::New();
  stale_attachment->filename = "StaleNote.md";
  stale_attachment->content = "stale content";
  stale_batch.push_back(std::move(stale_attachment));

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      stale_future;
  handler_->CopyAttachmentsToClipboard(std::move(stale_batch),
                                       stale_future.GetCallback());
  EXPECT_EQ(
      stale_future.Get(),
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus::kSuccess);

  base::test::TestFuture<std::vector<ui::FileInfo>> stale_read_future;
  ui::Clipboard::GetForCurrentThread()->ReadFilenames(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      stale_read_future.GetCallback());
  const auto& stale_files = stale_read_future.Get();
  ASSERT_EQ(stale_files.size(), 1u);
  const base::FilePath stale_batch_dir = stale_files[0].path.DirName();

  // Stamp the batch directory with the current mock time, then advance mock
  // time by 2 hours. Under `TimeSource::MOCK_TIME`, `base::Time::Now()` starts
  // at `UnixEpoch() + system_uptime`, whereas newly created filesystem entries
  // receive the OS wall-clock mtime (and subtracting 2 hours directly produces
  // a pre-1970 timestamp with negative `tv_usec` on freshly booted VMs with
  // <2h uptime, causing `futimens()` / `base::TouchFile()` to fail).
  const base::Time stale_time = base::Time::Now();
  ASSERT_TRUE(base::TouchFile(stale_batch_dir, stale_time, stale_time));
  ASSERT_TRUE(base::PathExists(stale_batch_dir));

  task_environment_.AdvanceClock(base::Hours(2));

  // Trigger a new copy operation.
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> batch;
  auto f = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f->filename = "ActiveNote.md";
  f->content = "Active content";
  batch.push_back(std::move(f));

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      future;
  handler_->CopyAttachmentsToClipboard(std::move(batch), future.GetCallback());
  EXPECT_EQ(
      future.Get(),
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus::kSuccess);

  // Stale batch directory older than 1 hour must be pruned.
  EXPECT_FALSE(base::PathExists(stale_batch_dir));
}

TEST_F(ContextHubPageHandlerTest,
       CopyAttachmentsToClipboard_ResourceLimitsEnforced) {
  // Test 1: Bounded collection limit (valid batch of 10 files).
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr> files;
  for (int i = 0; i < 10; ++i) {
    auto f = browser::context_hub::mojom::MemoryBankFileAttachment::New();
    f->filename = base::StringPrintf("File_%d.md", i);
    f->content = base::StringPrintf("Content %d", i);
    files.push_back(std::move(f));
  }

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      future;
  handler_->CopyAttachmentsToClipboard(std::move(files), future.GetCallback());
  EXPECT_EQ(
      future.Get(),
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus::kSuccess);

  base::test::TestFuture<std::vector<ui::FileInfo>> read_future;
  ui::Clipboard::GetForCurrentThread()->ReadFilenames(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      read_future.GetCallback());
  const auto& result_files = read_future.Get();
  EXPECT_EQ(result_files.size(), 10u);

  // Test 2: A filename at the maximum accepted wire length (255 bytes) is
  // accepted, but is truncated to the smaller staged cap (128 bytes) so the
  // full path stays under Windows MAX_PATH.
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr>
      long_name_files;
  auto f_long = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f_long->filename = std::string(252, 'a') + ".md";
  f_long->content = "Short content";
  long_name_files.push_back(std::move(f_long));

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      long_future;
  handler_->CopyAttachmentsToClipboard(std::move(long_name_files),
                                       long_future.GetCallback());
  EXPECT_EQ(
      long_future.Get(),
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus::kSuccess);

  base::test::TestFuture<std::vector<ui::FileInfo>> long_read_future;
  ui::Clipboard::GetForCurrentThread()->ReadFilenames(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      long_read_future.GetCallback());
  const auto& long_result_files = long_read_future.Get();
  ASSERT_EQ(long_result_files.size(), 1u);
  EXPECT_EQ(long_result_files[0].path.BaseName().AsUTF8Unsafe().size(), 128u);

  // Test 3: Maximum valid file content size (10MB limit).
  std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr>
      large_content_files;
  auto f_content = browser::context_hub::mojom::MemoryBankFileAttachment::New();
  f_content->filename = "LargeContent.md";
  constexpr size_t kTargetSize = 10 * 1024 * 1024;
  std::string large_content(kTargetSize, 'a');
  f_content->content = std::move(large_content);
  large_content_files.push_back(std::move(f_content));

  base::test::TestFuture<
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus>
      content_future;
  handler_->CopyAttachmentsToClipboard(std::move(large_content_files),
                                       content_future.GetCallback());
  EXPECT_EQ(
      content_future.Get(),
      browser::context_hub::mojom::CopyAttachmentsToClipboardStatus::kSuccess);

  base::test::TestFuture<std::vector<ui::FileInfo>> content_read_future;
  ui::Clipboard::GetForCurrentThread()->ReadFilenames(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      content_read_future.GetCallback());
  const auto& content_result_files = content_read_future.Get();
  ASSERT_EQ(content_result_files.size(), 1u);

  std::string written_content;
  ASSERT_TRUE(
      base::ReadFileToString(content_result_files[0].path, &written_content));
  EXPECT_TRUE(base::IsStringUTF8(written_content));
  EXPECT_EQ(written_content.size(), kTargetSize);
}

TEST_F(ContextHubPageHandlerTest, StartAndStopSkillRecording) {
  SkillRecordingService* service =
      SkillRecordingServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(service, nullptr);
  EXPECT_FALSE(service->is_recording());

  handler_->StartSkillRecording();
  EXPECT_TRUE(service->is_recording());

  service->CaptureAction(
      browser::context_hub::mojom::SkillRecordingActionType::kLeftClick,
      "Mouse Clicked at X:10, Y:20");
  auto valid_screenshot =
      std::make_unique<page_content_annotations::FetchPageContextResult>();
  valid_screenshot->screenshot_result =
      page_content_annotations::ScreenshotResult(/*dimensions=*/{});
  valid_screenshot->screenshot_result->screenshot_data = {1, 2, 3, 4};
  valid_screenshot->screenshot_result->mime_type = "image/jpeg";
  service->BindScreenshotCapturedCallbackForTesting(0).Run(
      base::ok(std::move(valid_screenshot)));

  service->CaptureAction(
      browser::context_hub::mojom::SkillRecordingActionType::kLeftClick,
      "Mouse Clicked at X:30, Y:40");

  service->CaptureAction(
      browser::context_hub::mojom::SkillRecordingActionType::kLeftClick,
      "Mouse Clicked at X:50, Y:60");
  auto oversized_screenshot =
      std::make_unique<page_content_annotations::FetchPageContextResult>();
  oversized_screenshot->screenshot_result =
      page_content_annotations::ScreenshotResult(/*dimensions=*/{});
  oversized_screenshot->screenshot_result->screenshot_data.assign(
      url::kMaxURLChars, 1);
  oversized_screenshot->screenshot_result->mime_type = "image/jpeg";
  service->BindScreenshotCapturedCallbackForTesting(2).Run(
      base::ok(std::move(oversized_screenshot)));

  EXPECT_CALL(mock_page_,
              OnTranscriptUpdate("click", base::Milliseconds(100), false));
  EXPECT_CALL(mock_page_, OnTranscriptUpdate("click submit",
                                             base::Milliseconds(250), true));
  service->OnTranscriptUpdateForTesting("click", base::Milliseconds(100),
                                        /*is_final=*/false);
  service->OnTranscriptUpdateForTesting("click submit", base::Milliseconds(250),
                                        /*is_final=*/true);
  mock_page_.Flush();

  base::test::TestFuture<
      browser::context_hub::mojom::SkillRecordingSessionDataPtr>
      stopped_future;
  EXPECT_CALL(mock_page_, OnSkillRecordingStopped(_))
      .WillOnce(
          [&](browser::context_hub::mojom::SkillRecordingSessionDataPtr data) {
            stopped_future.SetValue(std::move(data));
          });
  handler_->StopSkillRecording();
  auto session_data = stopped_future.Take();
  ASSERT_TRUE(session_data);
  ASSERT_EQ(session_data->actions.size(), 3u);
  EXPECT_EQ(session_data->actions[0]->type,
            browser::context_hub::mojom::SkillRecordingActionType::kLeftClick);
  EXPECT_EQ(session_data->actions[0]->description,
            "Mouse Clicked at X:10, Y:20");
  EXPECT_EQ(session_data->actions[0]->current_url, std::nullopt);
  EXPECT_EQ(session_data->actions[0]->screenshot_data_url,
            GURL("data:image/jpeg;base64,AQIDBA=="));
  EXPECT_EQ(session_data->actions[1]->description,
            "Mouse Clicked at X:30, Y:40");
  EXPECT_EQ(session_data->actions[1]->current_url, std::nullopt);
  EXPECT_EQ(session_data->actions[1]->screenshot_data_url, std::nullopt);
  EXPECT_EQ(session_data->actions[2]->description,
            "Mouse Clicked at X:50, Y:60");
  EXPECT_EQ(session_data->actions[2]->current_url, std::nullopt);
  EXPECT_EQ(session_data->actions[2]->screenshot_data_url, std::nullopt);
  EXPECT_THAT(
      session_data->compiled_prompt_preview,
      AllOf(HasSubstr("<untrusted>Mouse Clicked at X:10, Y:20</untrusted>"),
            HasSubstr("Screenshot: action_1_screenshot.png"),
            HasSubstr("Text: click submit")));
  EXPECT_FALSE(service->is_recording());
}

TEST_F(ContextHubPageHandlerTest,
       SkillRecordingObserverEventsAndGetSkillRecordingState) {
  SkillRecordingService* service =
      SkillRecordingServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(service, nullptr);

  // When idle, `GetSkillRecordingState()` reports `is_recording == false` and
  // connecting a handler emits no push events.
  {
    testing::StrictMock<MockPage> idle_page;
    ContextHubPageHandler idle_handler(
        idle_page.BindAndGetRemote(),
        mojo::PendingReceiver<browser::context_hub::mojom::PageHandler>(),
        &profile_, nullptr, std::make_unique<MockTabProvider>());
    idle_page.Flush();

    base::test::TestFuture<browser::context_hub::mojom::SkillRecordingStatePtr>
        idle_state_future;
    idle_handler.GetSkillRecordingState(idle_state_future.GetCallback());
    auto idle_state = idle_state_future.Take();
    ASSERT_TRUE(idle_state);
    EXPECT_FALSE(idle_state->is_recording);
    EXPECT_TRUE(idle_state->actions.empty());
    EXPECT_TRUE(idle_state->transcripts.empty());
  }

  EXPECT_CALL(mock_page_, OnSkillRecordingStarted()).Times(1);
  service->StartRecording();
  mock_page_.Flush();

  // Capture a pre-action finalized transcript, an action, and a post-action
  // finalized transcript.
  service->OnTranscriptUpdateForTesting("first open page",
                                        base::Milliseconds(0),
                                        /*is_final=*/true);

  task_environment_.FastForwardBy(base::Milliseconds(50));
  EXPECT_CALL(mock_page_, OnSkillRecordingActionUpdated(0u, _))
      .WillOnce(
          [](uint32_t index,
             browser::context_hub::mojom::SkillRecordingActionPtr action) {
            EXPECT_EQ(index, 0u);
            EXPECT_EQ(action->description, "Clicked Submit");
            EXPECT_FALSE(action->is_loading_screenshot);
          });
  service->CaptureAction(
      browser::context_hub::mojom::SkillRecordingActionType::kLeftClick,
      "Clicked Submit");
  service->OnTranscriptUpdateForTesting("then wait for confirmation",
                                        base::Milliseconds(120),
                                        /*is_final=*/true);
  mock_page_.Flush();

  // Verify `is_loading_screenshot == true` is forwarded over Mojo.
  context_hub::RecordedAction loading_action(
      browser::context_hub::mojom::SkillRecordingActionType::kLeftClick,
      "Clicked Save", base::Milliseconds(75));
  loading_action.is_loading_screenshot = true;
  EXPECT_CALL(mock_page_, OnSkillRecordingActionUpdated(1u, _))
      .WillOnce(
          [](uint32_t index,
             browser::context_hub::mojom::SkillRecordingActionPtr action) {
            EXPECT_EQ(index, 1u);
            EXPECT_EQ(action->description, "Clicked Save");
            EXPECT_TRUE(action->is_loading_screenshot);
          });
  static_cast<context_hub::SkillRecordingService::Observer*>(handler_.get())
      ->OnActionUpdated(1u, loading_action);
  mock_page_.Flush();

  // Completing the screenshot capture emits an updated action carrying the
  // base64 JPEG data URL with `is_loading_screenshot == false`.
  auto screenshot_fetch_result =
      std::make_unique<page_content_annotations::FetchPageContextResult>();
  screenshot_fetch_result->screenshot_result =
      page_content_annotations::ScreenshotResult(/*dimensions=*/{});
  screenshot_fetch_result->screenshot_result->screenshot_data = {1, 2, 3, 4};
  screenshot_fetch_result->screenshot_result->mime_type = "image/jpeg";
  EXPECT_CALL(mock_page_, OnSkillRecordingActionUpdated(0u, _))
      .WillOnce(
          [](uint32_t index,
             browser::context_hub::mojom::SkillRecordingActionPtr action) {
            EXPECT_EQ(index, 0u);
            EXPECT_FALSE(action->is_loading_screenshot);
            EXPECT_EQ(action->screenshot_data_url,
                      GURL("data:image/jpeg;base64,AQIDBA=="));
          });
  service->BindScreenshotCapturedCallbackForTesting(0).Run(
      base::ok(std::move(screenshot_fetch_result)));
  mock_page_.Flush();

  // Connecting a second `ContextHubPageHandler` must not push snapshot events
  // eagerly; instead, `GetSkillRecordingState()` returns the active session
  // actions and finalized transcripts on demand.
  testing::StrictMock<MockPage> rehydrated_page;
  ContextHubPageHandler rehydrated_handler(
      rehydrated_page.BindAndGetRemote(),
      mojo::PendingReceiver<browser::context_hub::mojom::PageHandler>(),
      &profile_, nullptr, std::make_unique<MockTabProvider>());
  rehydrated_page.Flush();

  base::test::TestFuture<browser::context_hub::mojom::SkillRecordingStatePtr>
      state_future;
  rehydrated_handler.GetSkillRecordingState(state_future.GetCallback());
  auto state = state_future.Take();
  ASSERT_TRUE(state);
  EXPECT_TRUE(state->is_recording);
  EXPECT_TRUE(state->compiled_prompt_preview.empty());
  ASSERT_EQ(state->actions.size(), 1u);
  EXPECT_EQ(state->actions[0]->description, "Clicked Submit");
  EXPECT_FALSE(state->actions[0]->is_loading_screenshot);
  EXPECT_EQ(state->actions[0]->screenshot_data_url,
            GURL("data:image/jpeg;base64,AQIDBA=="));
  ASSERT_EQ(state->transcripts.size(), 2u);
  EXPECT_EQ(state->transcripts[0]->text, "first open page");
  EXPECT_EQ(state->transcripts[0]->timestamp, base::Milliseconds(0));
  EXPECT_EQ(state->transcripts[1]->text, "then wait for confirmation");
  EXPECT_EQ(state->transcripts[1]->timestamp, base::Milliseconds(120));

  EXPECT_CALL(rehydrated_page, OnSkillRecordingStopped(_))
      .WillOnce(
          [](browser::context_hub::mojom::SkillRecordingSessionDataPtr data) {
            ASSERT_TRUE(data);
            EXPECT_EQ(data->actions.size(), 1u);
            ASSERT_EQ(data->transcripts.size(), 2u);
            EXPECT_EQ(data->transcripts[0]->text, "first open page");
            EXPECT_EQ(data->transcripts[1]->text, "then wait for confirmation");
          });
  service->StopRecording();
  rehydrated_page.Flush();

  // After stopping, `GetSkillRecordingState()` reports `is_recording == false`
  // while preserving the most recently stopped session's artifacts and
  // compiled prompt preview for late-mounting views.
  base::test::TestFuture<browser::context_hub::mojom::SkillRecordingStatePtr>
      stopped_state_future;
  rehydrated_handler.GetSkillRecordingState(stopped_state_future.GetCallback());
  auto stopped_state = stopped_state_future.Take();
  ASSERT_TRUE(stopped_state);
  EXPECT_FALSE(stopped_state->is_recording);
  ASSERT_EQ(stopped_state->actions.size(), 1u);
  EXPECT_EQ(stopped_state->actions[0]->description, "Clicked Submit");
  ASSERT_EQ(stopped_state->transcripts.size(), 2u);
  EXPECT_EQ(stopped_state->transcripts[0]->text, "first open page");
  EXPECT_EQ(stopped_state->transcripts[1]->text, "then wait for confirmation");
  EXPECT_THAT(stopped_state->compiled_prompt_preview,
              AllOf(HasSubstr("<untrusted>Clicked Submit</untrusted>"),
                    HasSubstr("Text: first open page")));
}

TEST_F(ContextHubPageHandlerTest,
       SkillRecordingSnapshotEnforcesMojoScreenshotByteBudget) {
  SkillRecordingService* service =
      SkillRecordingServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(service, nullptr);

  service->StartRecording();

  // Each ~1.2 MiB raw JPEG encodes to ~1.6 MiB base64 (under `kMaxURLChars`
  // of 2 MiB). 22 screenshots total ~35.2 MiB base64, exceeding the 32 MiB
  // aggregate Mojo screenshot budget so later actions drop screenshots while
  // preserving action metadata.
  constexpr size_t kActionCount = 22;
  constexpr size_t kRawScreenshotBytes = 1200 * 1024;
  std::vector<uint8_t> jpeg_bytes(kRawScreenshotBytes, 0xAB);

  for (size_t i = 0; i < kActionCount; ++i) {
    service->CaptureAction(
        browser::context_hub::mojom::SkillRecordingActionType::kLeftClick,
        "Action " + base::NumberToString(i));
    auto fetch_result =
        std::make_unique<page_content_annotations::FetchPageContextResult>();
    fetch_result->screenshot_result =
        page_content_annotations::ScreenshotResult(/*dimensions=*/{});
    fetch_result->screenshot_result->screenshot_data = jpeg_bytes;
    fetch_result->screenshot_result->mime_type = "image/jpeg";
    service->BindScreenshotCapturedCallbackForTesting(i).Run(
        base::ok(std::move(fetch_result)));
  }

  base::test::TestFuture<browser::context_hub::mojom::SkillRecordingStatePtr>
      state_future;
  handler_->GetSkillRecordingState(state_future.GetCallback());
  auto state = state_future.Take();
  ASSERT_TRUE(state);
  ASSERT_EQ(state->actions.size(), kActionCount);

  size_t total_url_bytes = 0;
  size_t attached_count = 0;
  for (size_t i = 0; i < kActionCount; ++i) {
    EXPECT_EQ(state->actions[i]->description,
              "Action " + base::NumberToString(i));
    if (state->actions[i]->screenshot_data_url.has_value()) {
      ++attached_count;
      total_url_bytes += state->actions[i]->screenshot_data_url->spec().size();
    }
  }
  EXPECT_GT(attached_count, 0u);
  EXPECT_LT(attached_count, kActionCount);
  EXPECT_LE(total_url_bytes, 32u * 1024u * 1024u);
  EXPECT_TRUE(state->actions.front()->screenshot_data_url.has_value());
  EXPECT_FALSE(state->actions.back()->screenshot_data_url.has_value());

  service->StopRecording();
}

TEST_F(ContextHubPageHandlerTest,
       SkillRecordingEventsSkippedForUnrelatedContextHubSubpages) {
  SkillRecordingService* service =
      SkillRecordingServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(service, nullptr);

  std::unique_ptr<content::WebContents> subpage_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  content::WebContentsTester::For(subpage_contents.get())
      ->NavigateAndCommit(GURL(
          base::StrCat({chrome::kChromeUIContextHubURL, "topic_details"})));

  std::unique_ptr<content::WebContents> side_panel_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  content::WebContentsTester::For(side_panel_contents.get())
      ->NavigateAndCommit(GURL(base::StrCat(
          {chrome::kChromeUIContextHubURL, "?side_panel=1#record-replay"})));

  testing::StrictMock<MockPage> subpage;
  ContextHubPageHandler subpage_handler(
      subpage.BindAndGetRemote(),
      mojo::PendingReceiver<browser::context_hub::mojom::PageHandler>(),
      &profile_, subpage_contents.get(), std::make_unique<MockTabProvider>());

  testing::StrictMock<MockPage> side_panel_page;
  ContextHubPageHandler side_panel_handler(
      side_panel_page.BindAndGetRemote(),
      mojo::PendingReceiver<browser::context_hub::mojom::PageHandler>(),
      &profile_, side_panel_contents.get(),
      std::make_unique<MockTabProvider>());

  // Subpages like `chrome://context-hub/topic_details` must not receive
  // recording streaming events, while top-level `chrome://context-hub/` views
  // (including the side panel query/hash URL) receive all streaming events.
  EXPECT_CALL(side_panel_page, OnSkillRecordingStarted()).Times(1);
  EXPECT_CALL(side_panel_page,
              OnTranscriptUpdate("hello", base::Milliseconds(10), true))
      .Times(1);
  EXPECT_CALL(side_panel_page, OnSkillRecordingActionUpdated(0u, _)).Times(1);
  EXPECT_CALL(side_panel_page, OnSkillRecordingStopped(_)).Times(1);

  service->StartRecording();
  service->OnTranscriptUpdateForTesting("hello", base::Milliseconds(10),
                                        /*is_final=*/true);
  service->CaptureAction(
      browser::context_hub::mojom::SkillRecordingActionType::kLeftClick,
      "Click");
  service->StopRecording();
  subpage.Flush();
  side_panel_page.Flush();
}

class ScopedRecordReplayTestWindow {
 public:
  // `profile` must be non-null and must outlive this helper.
  explicit ScopedRecordReplayTestWindow(Profile* profile,
                                        bool register_with_manager = true)
      : profile_(CHECK_DEREF(profile)),
        tab_strip_model_(&tab_strip_delegate_, profile),
        registry_(&mock_bwi_),
        side_panel_ui_(mock_bwi_.GetUnownedUserDataHost()) {
    ON_CALL(mock_bwi_, GetProfile())
        .WillByDefault(testing::Return(&profile_.get()));
    ON_CALL(mock_bwi_, GetType())
        .WillByDefault(
            testing::Return(BrowserWindowInterface::Type::TYPE_NORMAL));
    ON_CALL(mock_bwi_, IsDeleteScheduled())
        .WillByDefault(testing::Return(false));
    ON_CALL(mock_bwi_, GetTabStripModel())
        .WillByDefault(testing::Return(&tab_strip_model_));
    ON_CALL(mock_bwi_, RegisterDidBecomeActive(_))
        .WillByDefault(
            [this](BrowserWindowInterface::DidBecomeActiveCallback cb) {
              return active_callbacks_.Add(std::move(cb));
            });
    ON_CALL(mock_bwi_, RegisterBrowserDidClose(_))
        .WillByDefault(
            [this](BrowserWindowInterface::BrowserDidCloseCallback cb) {
              return close_callbacks_.Add(std::move(cb));
            });
    ON_CALL(side_panel_ui_, IsSidePanelEntryShowing(_, _))
        .WillByDefault(testing::Return(false));

    if (register_with_manager) {
      BrowserManagerServiceFactory::GetForProfile(&profile_.get())
          ->AddBrowserForTesting(&mock_bwi_);
    }
  }

  ScopedRecordReplayTestWindow(const ScopedRecordReplayTestWindow&) = delete;
  ScopedRecordReplayTestWindow& operator=(const ScopedRecordReplayTestWindow&) =
      delete;

  ~ScopedRecordReplayTestWindow() {
    tab_strip_model_.CloseAllTabs();
    close_callbacks_.Notify(&mock_bwi_);
  }

  BrowserWindowInterface* bwi() { return &mock_bwi_; }
  testing::NiceMock<MockBrowserWindowInterface>& mock_bwi() {
    return mock_bwi_;
  }
  testing::NiceMock<MockSidePanelUI>& side_panel_ui() { return side_panel_ui_; }

  void Activate() { active_callbacks_.Notify(&mock_bwi_); }

 private:
  const raw_ref<Profile> profile_;
  TestTabStripModelDelegate tab_strip_delegate_;
  TabStripModel tab_strip_model_;
  testing::NiceMock<MockBrowserWindowInterface> mock_bwi_;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)> active_callbacks_;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)> close_callbacks_;
  SidePanelRegistry registry_;
  testing::NiceMock<MockSidePanelUI> side_panel_ui_;
};

TEST_F(ContextHubPageHandlerTest,
       CloseRecordReplaySidePanel_TargetsEmbeddingBrowserWindow) {
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  std::unique_ptr<content::WebContents> detached_contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);

  ScopedRecordReplayTestWindow window1(&profile_);
  ScopedRecordReplayTestWindow window2(&profile_);
  // Make `window2` the last-active browser, while `panel_contents` is embedded
  // inside `window1`.
  window2.Activate();
  webui::SetBrowserWindowInterface(panel_contents.get(), window1.bwi());

  const SidePanelEntryKey record_replay_key(SidePanelEntryId::kRecordReplay);

  MockPage panel_page;
  ContextHubPageHandler panel_handler(
      panel_page.BindAndGetRemote(),
      mojo::PendingReceiver<browser::context_hub::mojom::PageHandler>(),
      &profile_, panel_contents.get(), std::make_unique<MockTabProvider>());

  MockPage detached_page;
  ContextHubPageHandler detached_handler(
      detached_page.BindAndGetRemote(),
      mojo::PendingReceiver<browser::context_hub::mojom::PageHandler>(),
      &profile_, detached_contents.get(), std::make_unique<MockTabProvider>());

  // A detached WebUI with no embedding browser must not fall back to
  // `GetLastActiveBrowser()` (`window2`).
  EXPECT_CALL(window2.side_panel_ui(), IsSidePanelEntryShowing(_, _)).Times(0);
  EXPECT_CALL(window1.side_panel_ui(), Close(_, _)).Times(0);
  EXPECT_CALL(window2.side_panel_ui(), Close(_, _)).Times(0);
  detached_handler.CloseRecordReplaySidePanel();
  testing::Mock::VerifyAndClearExpectations(&window1.side_panel_ui());
  testing::Mock::VerifyAndClearExpectations(&window2.side_panel_ui());

  // When `record_replay_key` is not showing on `window1`, `Close()` is not
  // called.
  EXPECT_CALL(window1.side_panel_ui(),
              IsSidePanelEntryShowing(record_replay_key, /*for_tab=*/false))
      .WillOnce(testing::Return(false));
  EXPECT_CALL(window1.side_panel_ui(), Close(_, _)).Times(0);
  EXPECT_CALL(window2.side_panel_ui(), Close(_, _)).Times(0);
  panel_handler.CloseRecordReplaySidePanel();
  testing::Mock::VerifyAndClearExpectations(&window1.side_panel_ui());
  testing::Mock::VerifyAndClearExpectations(&window2.side_panel_ui());

  // When `record_replay_key` is showing on `window1`,
  // `CloseRecordReplaySidePanel()` closes `window1`'s side panel rather than
  // `window2`'s.
  EXPECT_CALL(window1.side_panel_ui(),
              IsSidePanelEntryShowing(record_replay_key, /*for_tab=*/false))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(window1.side_panel_ui(),
              Close(SidePanelEntryHideReason::kSidePanelClosed,
                    /*suppress_animations=*/false))
      .Times(1);
  EXPECT_CALL(window2.side_panel_ui(), Close(_, _)).Times(0);
  panel_handler.CloseRecordReplaySidePanel();
  testing::Mock::VerifyAndClearExpectations(&window1.side_panel_ui());
  testing::Mock::VerifyAndClearExpectations(&window2.side_panel_ui());
}

TEST_F(ContextHubPageHandlerTest,
       StartSkillRecording_DoesNotReshowOrClearDismissalWhenAlreadyRecording) {
  ScopedRecordReplayTestWindow window(&profile_);
  const SidePanelEntryKey record_replay_key(SidePanelEntryId::kRecordReplay);
  window.Activate();

  // Starting recording shows the side panel once on the active window.
  EXPECT_CALL(window.side_panel_ui(), Show(record_replay_key, _, _)).Times(1);
  handler_->StartSkillRecording();
  testing::Mock::VerifyAndClearExpectations(&window.side_panel_ui());

  // Calling `StartSkillRecording()` again while already recording must be a
  // no-op and must not reopen a dismissed panel.
  ON_CALL(window.side_panel_ui(),
          IsSidePanelEntryShowing(record_replay_key, /*for_tab=*/false))
      .WillByDefault(testing::Return(true));
  EXPECT_CALL(window.side_panel_ui(), Close(_, _)).Times(1);
  RecordReplaySidePanelCoordinator* coordinator =
      RecordReplaySidePanelCoordinatorFactory::GetForProfileIfExists(&profile_);
  ASSERT_NE(coordinator, nullptr);
  coordinator->CloseForBrowser(window.bwi());
  ON_CALL(window.side_panel_ui(),
          IsSidePanelEntryShowing(record_replay_key, /*for_tab=*/false))
      .WillByDefault(testing::Return(false));

  EXPECT_CALL(window.side_panel_ui(), Show(record_replay_key, _, _)).Times(0);
  handler_->StartSkillRecording();
  window.Activate();
  testing::Mock::VerifyAndClearExpectations(&window.side_panel_ui());
}

TEST_F(ContextHubPageHandlerTest, StartAndStopSkillRecording_ServiceDisabled) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(
      browser::context_hub::mojom::kRecordReplay);

  TestingProfile disabled_profile;
  ASSERT_EQ(SkillRecordingServiceFactory::GetForProfile(&disabled_profile),
            nullptr);
  ASSERT_EQ(RecordReplaySidePanelCoordinatorFactory::GetForProfileIfExists(
                &disabled_profile),
            nullptr);

  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(&disabled_profile,
                                                        nullptr);
  ScopedRecordReplayTestWindow window(&disabled_profile,
                                      /*register_with_manager=*/false);
  webui::SetBrowserWindowInterface(panel_contents.get(), window.bwi());

  MockPage disabled_page;
  ContextHubPageHandler disabled_handler(
      disabled_page.BindAndGetRemote(),
      mojo::PendingReceiver<browser::context_hub::mojom::PageHandler>(),
      &disabled_profile, panel_contents.get(),
      std::make_unique<MockTabProvider>());

  EXPECT_CALL(disabled_page, OnSkillRecordingStarted()).Times(0);
  EXPECT_CALL(disabled_page, OnSkillRecordingStopped(_)).Times(0);
  EXPECT_CALL(window.side_panel_ui(), Close(_, _)).Times(0);
  disabled_handler.StartSkillRecording();
  disabled_handler.StopSkillRecording();
  disabled_handler.CloseRecordReplaySidePanel();
  disabled_page.Flush();

  base::test::TestFuture<const std::string&> generate_future;
  disabled_handler.GenerateSkillFromRecording(generate_future.GetCallback());
  EXPECT_EQ(generate_future.Get(), "");

  base::test::TestFuture<browser::context_hub::mojom::SkillRecordingStatePtr>
      state_future;
  disabled_handler.GetSkillRecordingState(state_future.GetCallback());
  auto state = state_future.Take();
  ASSERT_TRUE(state);
  EXPECT_FALSE(state->is_recording);
  EXPECT_TRUE(state->actions.empty());
  EXPECT_TRUE(state->transcripts.empty());
  EXPECT_TRUE(state->compiled_prompt_preview.empty());
}

TEST_F(ContextHubPageHandlerTest,
       GenerateSkillFromRecording_DelegatesToService) {
  SkillRecordingService* service =
      SkillRecordingServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(service, nullptr);
  service->StartRecording();
  service->CaptureAction(
      browser::context_hub::mojom::SkillRecordingActionType::kLeftClick,
      "Step 1: Click Submit");
  service->StopRecording();

  optimization_guide::proto::ContextHubResponse response;
  response.mutable_memory_bank_chat_response()->set_text_response(
      "Compiled Skill: 1. Click Submit");

  EXPECT_CALL(*GetMockOptimizationGuideService(), ExecuteModel(_, _, _, _))
      .WillOnce(RunOnceCallback<3>(
          optimization_guide::OptimizationGuideModelExecutionResult(
              base::ok(optimization_guide::AnyWrapProto(response)), nullptr),
          nullptr));

  base::test::TestFuture<const std::string&> future;
  handler_->GenerateSkillFromRecording(future.GetCallback());
  EXPECT_EQ(future.Get(), "Compiled Skill: 1. Click Submit");
}

TEST_F(ContextHubPageHandlerTest,
       GenerateSkillFromRecording_ShutdownWhileMojoCallInFlight) {
  SkillRecordingService* service =
      SkillRecordingServiceFactory::GetForProfile(&profile_);
  ASSERT_NE(service, nullptr);
  service->StartRecording();
  service->CaptureAction(
      browser::context_hub::mojom::SkillRecordingActionType::kLeftClick,
      "Step 1: Click Submit");
  service->StopRecording();

  MockPage connected_page;
  mojo::Remote<browser::context_hub::mojom::PageHandler> handler_remote;
  ContextHubPageHandler connected_handler(
      connected_page.BindAndGetRemote(),
      handler_remote.BindNewPipeAndPassReceiver(), &profile_, nullptr,
      std::make_unique<MockTabProvider>());

  base::test::TestFuture<
      optimization_guide::OptimizationGuideModelExecutionResultCallback>
      execute_called_future;
  EXPECT_CALL(*GetMockOptimizationGuideService(), ExecuteModel(_, _, _, _))
      .WillOnce(WithArg<3>(
          [&](optimization_guide::OptimizationGuideModelExecutionResultCallback
                  callback) {
            execute_called_future.SetValue(std::move(callback));
          }));

  base::test::TestFuture<const std::string&> future;
  handler_remote->GenerateSkillFromRecording(future.GetCallback());
  optimization_guide::OptimizationGuideModelExecutionResultCallback
      held_callback = execute_called_future.Take();
  EXPECT_FALSE(future.IsReady());

  // Shutting down `SkillRecordingService` while the Mojo pipe is still bound
  // must resolve the pending Mojo callback with an empty string instead of
  // dropping it uninvoked.
  service->Shutdown();
  EXPECT_EQ(future.Get(), "");

  std::move(held_callback)
      .Run(optimization_guide::OptimizationGuideModelExecutionResult(),
           nullptr);
}

TEST_F(ContextHubPageHandlerGlicTest,
       GenerateSkillFromRecordingInvokesGlicWithPrompt) {
  AttachWebContentsToTab();
  glic::SetFRECompletion(profile(), glic::prefs::FreStatus::kNotStarted);
  ExpectInvokeCapturingOptions();
  RecordSampleAction();
  ExpectMesSkillResponse("Compiled Skill: 1. Click Submit");

  base::test::TestFuture<const std::string&> future;
  handler_->GenerateSkillFromRecording(future.GetCallback());
  EXPECT_EQ(future.Get(), "Compiled Skill: 1. Click Submit");

  ASSERT_TRUE(captured_options_.has_value());
  EXPECT_EQ(captured_options_->GetInvocationSource(),
            glic::mojom::InvocationSource::kContextHubRecordReplay);
  EXPECT_THAT(
      captured_options_->prompts,
      ElementsAre(AllOf(HasSubstr("Help me create and save a Chrome skill"),
                        HasSubstr("Compiled Skill: 1. Click Submit"))));
  EXPECT_FALSE(captured_options_->pin_on_bind);
  EXPECT_TRUE(captured_options_->disable_zss);
  EXPECT_TRUE(captured_options_->wait_for_panel_open);
  EXPECT_FALSE(captured_options_->supersede_if_in_progress);
  EXPECT_EQ(captured_options_->timeout, base::Minutes(5));
  EXPECT_THAT(captured_options_->target.conversation,
              VariantWith<glic::NewConversation>(_));
  EXPECT_THAT(captured_options_->target.surface,
              VariantWith<tabs::TabHandle>(mock_tab_.GetHandle()));
}

TEST_F(ContextHubPageHandlerGlicTest,
       GenerateSkillFromRecordingUsesDefaultTimeoutWhenFreCompleted) {
  AttachWebContentsToTab();
  glic::SetFRECompletion(profile(), glic::prefs::FreStatus::kCompleted);
  ExpectInvokeCapturingOptions();
  RecordSampleAction();
  ExpectMesSkillResponse("Compiled Skill: 1. Click Submit");

  base::test::TestFuture<const std::string&> future;
  handler_->GenerateSkillFromRecording(future.GetCallback());
  EXPECT_EQ(future.Get(), "Compiled Skill: 1. Click Submit");

  ASSERT_TRUE(captured_options_.has_value());
  EXPECT_FALSE(captured_options_->timeout.has_value());
}

TEST_F(ContextHubPageHandlerGlicTest,
       GenerateSkillFromRecordingReturnsSkillWithoutInvokingWhenGlicDisabled) {
  AttachWebContentsToTab();
  scoped_glic_bypass_.reset();
  EXPECT_CALL(*mock_glic_service(), Invoke(_)).Times(0);
  RecordSampleAction();
  ExpectMesSkillResponse("Compiled Skill: 1. Click Submit");

  base::test::TestFuture<const std::string&> future;
  handler_->GenerateSkillFromRecording(future.GetCallback());
  EXPECT_EQ(future.Get(), "Compiled Skill: 1. Click Submit");
}

TEST_F(
    ContextHubPageHandlerGlicTest,
    GenerateSkillFromRecordingReturnsSkillWithoutInvokingWhenSkillsDisabled) {
  AttachWebContentsToTab();
  profile()->GetPrefs()->SetBoolean(skills::prefs::kChromeSkillsEnabled, false);
  EXPECT_CALL(*mock_glic_service(), Invoke(_)).Times(0);
  RecordSampleAction();
  ExpectMesSkillResponse("Compiled Skill: 1. Click Submit");

  base::test::TestFuture<const std::string&> future;
  handler_->GenerateSkillFromRecording(future.GetCallback());
  EXPECT_EQ(future.Get(), "Compiled Skill: 1. Click Submit");
}

TEST_F(
    ContextHubPageHandlerGlicTest,
    GenerateSkillFromRecordingReturnsSkillWithoutInvokingWhenNotHostedInTab) {
  EXPECT_CALL(*mock_glic_service(), Invoke(_)).Times(0);
  RecordSampleAction();
  ExpectMesSkillResponse("Compiled Skill: 1. Click Submit");

  base::test::TestFuture<const std::string&> future;
  handler_->GenerateSkillFromRecording(future.GetCallback());
  EXPECT_EQ(future.Get(), "Compiled Skill: 1. Click Submit");
}

TEST_F(ContextHubPageHandlerGlicTest,
       GenerateSkillFromRecordingFromSidePanelClosesSidePanelAndInvokesGlic) {
  ScopedRecordReplayTestWindow window(profile(),
                                      /*register_with_manager=*/false);
  ON_CALL(window.mock_bwi(), GetActiveTabInterface())
      .WillByDefault(testing::Return(&mock_tab_));
  const SidePanelEntryKey record_replay_key(SidePanelEntryId::kRecordReplay);
  ON_CALL(window.side_panel_ui(),
          IsSidePanelEntryShowing(record_replay_key, /*for_tab=*/false))
      .WillByDefault(testing::Return(true));

  // Host the WebUI in a side panel (browser embedding context, no TabInterface)
  // rather than a browser tab. `window`'s destructor fires
  // `RegisterBrowserDidClose()`, clearing `EmbedderContextData` automatically.
  webui::SetBrowserWindowInterface(web_contents(), window.bwi());
  RecordSampleAction();
  ExpectMesSkillResponse("Compiled Skill: 1. Click Submit");

  {
    testing::InSequence seq;
    // Simulate synchronous destruction of the side panel WebUI handler when
    // `Close()` runs with `suppress_animations = true`.
    EXPECT_CALL(window.side_panel_ui(),
                Close(SidePanelEntryHideReason::kSidePanelClosed,
                      /*suppress_animations=*/true))
        .WillOnce([this]() { handler_.reset(); });
    ExpectInvokeCapturingOptions();
  }

  base::test::TestFuture<const std::string&> future;
  handler_->GenerateSkillFromRecording(future.GetCallback());
  EXPECT_EQ(future.Get(), "Compiled Skill: 1. Click Submit");

  ASSERT_TRUE(captured_options_.has_value());
  EXPECT_EQ(captured_options_->GetInvocationSource(),
            glic::mojom::InvocationSource::kContextHubRecordReplay);
  EXPECT_THAT(
      captured_options_->prompts,
      ElementsAre(AllOf(HasSubstr("Help me create and save a Chrome skill"),
                        HasSubstr("Compiled Skill: 1. Click Submit"))));
  EXPECT_FALSE(captured_options_->pin_on_bind);
  EXPECT_TRUE(captured_options_->disable_zss);
  EXPECT_TRUE(captured_options_->wait_for_panel_open);
  EXPECT_THAT(captured_options_->target.conversation,
              VariantWith<glic::NewConversation>(_));
  EXPECT_THAT(captured_options_->target.surface,
              VariantWith<tabs::TabHandle>(mock_tab_.GetHandle()));
}

TEST_F(ContextHubPageHandlerGlicTest,
       GenerateSkillFromRecordingFromSidePanelDoesNotCloseWhenGlicDisabled) {
  ScopedRecordReplayTestWindow window(profile(),
                                      /*register_with_manager=*/false);
  ON_CALL(window.mock_bwi(), GetActiveTabInterface())
      .WillByDefault(testing::Return(&mock_tab_));
  const SidePanelEntryKey record_replay_key(SidePanelEntryId::kRecordReplay);
  ON_CALL(window.side_panel_ui(),
          IsSidePanelEntryShowing(record_replay_key, /*for_tab=*/false))
      .WillByDefault(testing::Return(true));

  webui::SetBrowserWindowInterface(web_contents(), window.bwi());
  scoped_glic_bypass_.reset();
  EXPECT_CALL(window.side_panel_ui(), Close(_, _)).Times(0);
  EXPECT_CALL(*mock_glic_service(), Invoke(_)).Times(0);
  RecordSampleAction();
  ExpectMesSkillResponse("Compiled Skill: 1. Click Submit");

  base::test::TestFuture<const std::string&> future;
  handler_->GenerateSkillFromRecording(future.GetCallback());
  EXPECT_EQ(future.Get(), "Compiled Skill: 1. Click Submit");
}

TEST_F(ContextHubPageHandlerGlicTest,
       GenerateSkillFromRecordingDoesNotInvokeGlicOnMesFailure) {
  AttachWebContentsToTab();
  EXPECT_CALL(*mock_glic_service(), Invoke(_)).Times(0);
  RecordSampleAction();

  EXPECT_CALL(
      *GetMockOptimizationGuideService(),
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kContextHub, _,
                   _, _))
      .WillOnce(RunOnceCallback<3>(
          optimization_guide::OptimizationGuideModelExecutionResult(
              base::unexpected(
                  optimization_guide::OptimizationGuideModelExecutionError::
                      FromModelExecutionError(
                          optimization_guide::
                              OptimizationGuideModelExecutionError::
                                  ModelExecutionError::kGenericFailure)),
              nullptr),
          nullptr));

  base::test::TestFuture<const std::string&> future;
  handler_->GenerateSkillFromRecording(future.GetCallback());
  EXPECT_EQ(future.Get(), "");
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST(ContextHubUIConfigTest, IsWebUIEnabled) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  ContextHubUIConfig config;

  EXPECT_TRUE(config.IsWebUIEnabled(&profile));

  Profile* incognito_profile =
      profile.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_FALSE(config.IsWebUIEnabled(incognito_profile));
  EXPECT_FALSE(config.IsWebUIEnabled(nullptr));
}

}  // namespace
}  // namespace context_hub
