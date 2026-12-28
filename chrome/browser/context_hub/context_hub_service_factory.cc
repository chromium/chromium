// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/context_hub_service_factory.h"

#include <memory>
#include <utility>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/context_hub/auto_todos/in_memory_auto_todos_store.h"
#include "chrome/browser/context_hub/context_hub_service.h"
#include "chrome/browser/context_hub/features.h"
#include "chrome/browser/context_hub/memory_bank/database_memory_bank.h"
#include "chrome/browser/context_hub/memory_bank/in_memory_memory_bank.h"
#include "chrome/browser/context_hub/memory_bank/noop_memory_bank.h"
#include "chrome/browser/context_hub/memory_bank/tab_context_sync_memory_bank.h"
#include "chrome/browser/context_hub/project_resume/in_memory_project_resume_store.h"
#include "chrome/browser/context_hub/storage/context_hub_backend_impl.h"
#include "chrome/browser/context_hub/tab_group_store/in_memory_tab_group_store.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/page_content_annotations/page_content_extraction_service_factory.h"
#include "chrome/browser/passage_embeddings/chrome_passage_embeddings_service_controller.h"
#include "chrome/browser/passage_embeddings/passage_embedder_model_observer_factory.h"
#include "chrome/browser/personal_context/personal_context_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/tab_context_sync_service_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-features.h"
#include "chrome/common/chrome_features.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/core/model_execution/remote_model_executor.h"
#include "components/page_content_annotations/content/page_content_extraction_service.h"
#include "components/passage_embeddings/core/passage_embeddings_service_controller.h"
#include "components/passage_embeddings/core/passage_embeddings_types.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync_tab_context/tab_context_sync_service.h"
#include "sql/database.h"

namespace {
constexpr base::FilePath::CharType kContextHubDatabaseFileName[] =
    FILE_PATH_LITERAL("ContextHub.db");
}  // namespace

// static
context_hub::ContextHubService* ContextHubServiceFactory::GetForProfile(
    Profile* profile) {
  if (!profile) {
    return nullptr;
  }
  return static_cast<context_hub::ContextHubService*>(
      GetInstance()->GetServiceForBrowserContext(profile, true));
}

// static
ContextHubServiceFactory* ContextHubServiceFactory::GetInstance() {
  static base::NoDestructor<ContextHubServiceFactory> instance;
  return instance.get();
}

ContextHubServiceFactory::ContextHubServiceFactory()
    : ProfileKeyedServiceFactory(
          "ContextHubService",
          ProfileSelections::Builder()
              .WithRegular(ProfileSelection::kOriginalOnly)
              .Build()) {
  DependsOn(IdentityManagerFactory::GetInstance());
  DependsOn(PersonalContextServiceFactory::GetInstance());
  DependsOn(OptimizationGuideKeyedServiceFactory::GetInstance());
  DependsOn(tab_groups::TabGroupSyncServiceFactory::GetInstance());
  DependsOn(page_content_annotations::PageContentExtractionServiceFactory::
                GetInstance());
  DependsOn(
      passage_embeddings::PassageEmbedderModelObserverFactory::GetInstance());
  DependsOn(TabContextSyncServiceFactory::GetInstance());
  DependsOn(TemplateURLServiceFactory::GetInstance());
}

ContextHubServiceFactory::~ContextHubServiceFactory() = default;

bool ContextHubServiceFactory::ServiceIsCreatedWithBrowserContext() const {
  return !features::IsLazyGlicKeyedServicesEnabled();
}

bool ContextHubServiceFactory::ServiceIsCreatedAfterStartup() const {
  return features::IsLazyGlicKeyedServicesEnabled();
}

std::unique_ptr<KeyedService>
ContextHubServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  if (!base::FeatureList::IsEnabled(context_hub::features::kContextHub)) {
    return nullptr;
  }
  Profile* profile = Profile::FromBrowserContext(context);
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager) {
    return nullptr;
  }
  personal_context::PersonalContextService* personal_context_service =
      PersonalContextServiceFactory::GetForProfile(profile);
  if (!personal_context_service) {
    return nullptr;
  }
  OptimizationGuideKeyedService* optimization_guide_service =
      OptimizationGuideKeyedServiceFactory::GetForProfile(profile);
  if (!optimization_guide_service) {
    return nullptr;
  }
  tab_groups::TabGroupSyncService* tab_group_sync_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile);
  if (!tab_group_sync_service) {
    return nullptr;
  }
  page_content_annotations::PageContentExtractionService*
      page_content_extraction_service = page_content_annotations::
          PageContentExtractionServiceFactory::GetForProfile(profile);
  if (!page_content_extraction_service) {
    return nullptr;
  }

  base::FilePath db_path =
      profile->GetPath().Append(kContextHubDatabaseFileName);

  std::unique_ptr<context_hub::ContextHubBackend> backend;
  std::unique_ptr<context_hub::MemoryBank> memory_bank;
  if (base::FeatureList::IsEnabled(context_hub::features::kMemoryBanks)) {
    if (base::FeatureList::IsEnabled(
            context_hub::features::kContextHubTabContextSyncStorage)) {
      sync_tab_context::TabContextSyncService* tab_context_sync_service =
          TabContextSyncServiceFactory::GetForProfile(profile);

      if (tab_context_sync_service) {
        memory_bank = std::make_unique<context_hub::TabContextSyncMemoryBank>(
            profile->GetPrefs(), *tab_context_sync_service);
      } else {
        LOG(WARNING) << "TabContextSyncService missing. Falling back to NoOp.";
        memory_bank = std::make_unique<context_hub::NoOpMemoryBank>();
      }
    } else if (base::FeatureList::IsEnabled(
                   context_hub::features::kContextHubDatabaseStorage)) {
      backend = std::make_unique<context_hub::ContextHubBackendImpl>(db_path);
      memory_bank = std::make_unique<context_hub::DatabaseMemoryBank>(*backend);
    } else {
      memory_bank = std::make_unique<context_hub::InMemoryMemoryBank>();
    }
  } else {
    memory_bank = std::make_unique<context_hub::NoOpMemoryBank>();
  }
  std::unique_ptr<context_hub::TabGroupStore> tab_group_store;
  if (base::FeatureList::IsEnabled(
          browser::context_hub::mojom::kAutoTabGroups)) {
    tab_group_store = std::make_unique<context_hub::InMemoryTabGroupStore>();
  }
  std::unique_ptr<context_hub::AutoTodosStore> auto_todos_store;
  if (base::FeatureList::IsEnabled(browser::context_hub::mojom::kAutoTodos)) {
    auto_todos_store = std::make_unique<context_hub::InMemoryAutoTodosStore>();
  }
  std::unique_ptr<context_hub::ProjectResumeStore> project_resume_store;
  if (base::FeatureList::IsEnabled(
          browser::context_hub::mojom::kProjectResume)) {
    project_resume_store =
        std::make_unique<context_hub::InMemoryProjectResumeStore>();
  }

  if (!backend) {
    // If database storage is disabled by feature flags, attempt to delete any
    // existing database on disk.
    base::ThreadPool::PostTaskAndReply(
        FROM_HERE,
        {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
         base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
        base::BindOnce(
            [](const base::FilePath& path) { sql::Database::Delete(path); },
            db_path),
        base::DoNothing());
  }

  // Embeddings are only stored in the database backend. The model observer is
  // what downloads the embeddings model, so without it there is no model to
  // run and the embedder is left unset.
  passage_embeddings::Embedder* embedder = nullptr;
  passage_embeddings::EmbedderMetadataProvider* embedder_metadata_provider =
      nullptr;
  std::unique_ptr<optimization_guide::ModelBrokerClient> model_broker_client;
  if (backend &&
      passage_embeddings::PassageEmbedderModelObserverFactory::GetForProfile(
          profile)) {
    passage_embeddings::PassageEmbeddingsServiceController* controller =
        passage_embeddings::GetChromePassageEmbeddingsServiceController();
    embedder = controller->GetEmbedder();
    embedder_metadata_provider = controller;
    if (embedder && base::FeatureList::IsEnabled(
                        context_hub::features::kMemoryBankImageCaptions)) {
      model_broker_client =
          optimization_guide_service->CreateModelBrokerClient();
    }
  }

  return std::make_unique<context_hub::ContextHubService>(
      profile, identity_manager, personal_context_service,
      optimization_guide_service, tab_group_sync_service,
      page_content_extraction_service, embedder, embedder_metadata_provider,
      std::move(memory_bank), std::move(tab_group_store), std::move(backend),
      std::move(auto_todos_store), std::move(model_broker_client),
      std::move(project_resume_store));
}
