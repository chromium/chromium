// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXT_HUB_CONTEXT_HUB_SERVICE_H_
#define CHROME_BROWSER_CONTEXT_HUB_CONTEXT_HUB_SERVICE_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <queue>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/lru_cache.h"
#include "base/containers/span.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/power_monitor/power_observer.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "base/types/id_type.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "chrome/browser/context_hub/auto_todos/auto_todo_entry.h"
#include "chrome/browser/context_hub/auto_todos/auto_todos_store.h"
#include "chrome/browser/context_hub/memory_bank/memory_bank.h"
#include "chrome/browser/context_hub/memory_bank/memory_bank_chat_types.h"
#include "chrome/browser/context_hub/project_resume/project_resume_store.h"
#include "chrome/browser/context_hub/tab_group_store/tab_group_entry.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/optimization_guide/proto/features/context_hub.pb.h"
#include "components/passage_embeddings/core/passage_embeddings_types.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/personal_context/proto/features/auto_todos.pb.h"
#include "components/personal_context/proto/features/smart_search.pb.h"
#include "components/saved_tab_groups/public/types.h"
#include "components/signin/public/identity_manager/identity_manager.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_tab_strip_tracker_delegate.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#endif

class GURL;
class Profile;

#if !BUILDFLAG(IS_ANDROID)
class BrowserTabStripTracker;
class BrowserWindowInterface;
class TabStripModel;
class TabStripModelChange;
struct TabStripSelectionChange;
#endif

namespace content {
class Page;
class WebContents;
}  // namespace content

namespace image_fetcher {
class ImageFetcher;
}  // namespace image_fetcher

namespace net {
class BackoffEntry;
}  // namespace net

namespace optimization_guide {
class ModelBrokerClient;
class ModelQualityLogEntry;
class RemoteModelExecutor;
struct OptimizationGuideModelExecutionResult;
}  // namespace optimization_guide

namespace page_content_annotations {
class PageContentExtractionService;
struct ExtractedPageContentResult;
}  // namespace page_content_annotations

namespace personal_context {
class PersonalContextService;
}  // namespace personal_context

namespace tab_groups {
class TabGroupSyncService;
}  // namespace tab_groups

namespace context_hub {

class ContextHubBackend;
class ImageCaptionJob;
class ProjectResumeFetcher;
class TabGroupStore;
struct FetchedChatImage;
struct ProjectResumeFetchResult;

class ContextHubService : public KeyedService,
                          public AutoTodosStore::Observer,
                          public MemoryBank::Observer,
                          public passage_embeddings::EmbedderMetadataObserver,
                          public signin::IdentityManager::Observer,
                          public base::PowerSuspendObserver
#if !BUILDFLAG(IS_ANDROID)
    ,
                          public BrowserTabStripTrackerDelegate,
                          public TabStripModelObserver
#endif
{
 public:
  class Observer : public base::CheckedObserver {
   public:
    virtual void OnAutoTodosChanged(base::span<const AutoTodoEntry> entries) {}
    virtual void OnFirstPartyAutoTodosGenerationStateChanged(
        bool is_generating) {}
    virtual void OnThirdPartyAutoTodosGenerationStateChanged(
        bool is_generating) {}
    virtual void OnMemoryBankEntryAdded(const MemoryBankEntry& entry) {}
    virtual void OnMemoryBankEntryUpdated(
        int64_t id,
        const std::vector<std::string>& tags,
        const std::optional<std::string>& note,
        const std::optional<std::string>& collection) {}
    virtual void OnMemoryBankEntriesDeleted(const std::vector<int64_t>& ids) {}
    // Called with the effective Auto Tab Groups preferences (the stored
    // document, or the defaults when nothing is stored) whenever they change.
    // `source` says what changed them.
    virtual void OnAutoTabGroupsPreferencesChanged(
        const std::string& effective_text,
        browser::context_hub::mojom::PreferencesChangeSource source) {}
  };

  // Hard cap, in UTF-8 bytes, on the Auto Tab Groups preferences document kept
  // in the browser process. Defined in `context_hub.mojom` so the IPC bound
  // and WebUI share the single compile-time constant.
  static constexpr size_t kMaxAutoTabGroupsPreferencesLength =
      browser::context_hub::mojom::kMaxAutoTabGroupsPreferencesLength;

  ContextHubService(
      Profile* profile,
      signin::IdentityManager* identity_manager,
      personal_context::PersonalContextService* personal_context_service,
      optimization_guide::RemoteModelExecutor*
          optimization_guide_remote_model_executor,
      tab_groups::TabGroupSyncService* tab_group_sync_service,
      page_content_annotations::PageContentExtractionService*
          page_content_extraction_service,
      passage_embeddings::Embedder* embedder,
      passage_embeddings::EmbedderMetadataProvider* embedder_metadata_provider,
      std::unique_ptr<MemoryBank> memory_bank,
      std::unique_ptr<TabGroupStore> tab_group_store,
      std::unique_ptr<ContextHubBackend> context_hub_backend,
      std::unique_ptr<AutoTodosStore> auto_todos_store,
      std::unique_ptr<optimization_guide::ModelBrokerClient>
          model_broker_client,
      std::unique_ptr<ProjectResumeStore> project_resume_store = nullptr);

  ContextHubService(const ContextHubService&) = delete;
  ContextHubService& operator=(const ContextHubService&) = delete;
  ~ContextHubService() override;

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // AutoTodosStore::Observer:
  void OnAutoTodosChanged(base::span<const AutoTodoEntry> entries) override;

  // MemoryBank::Observer:
  void OnMemoryBankEntryAdded(const MemoryBankEntry& entry) override;
  void OnMemoryBankEntryUpdated(
      int64_t id,
      const std::vector<std::string>& tags,
      const std::optional<std::string>& note,
      const std::optional<std::string>& collection) override;
  void OnMemoryBankEntriesDeleted(const std::vector<int64_t>& ids) override;

  // passage_embeddings::EmbedderMetadataObserver:
  void EmbedderMetadataUpdated(
      passage_embeddings::EmbedderMetadata metadata) override;

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnRefreshTokensLoaded() override;
  void OnErrorStateOfRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info,
      const GoogleServiceAuthError& error,
      signin_metrics::SourceForRefreshTokenOperation token_operation_source)
      override;

  // base::PowerSuspendObserver:
  void OnResume() override;

#if !BUILDFLAG(IS_ANDROID)
  // BrowserTabStripTrackerDelegate:
  bool ShouldTrackBrowser(BrowserWindowInterface* browser) override;

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;
#endif

  // Generates 1P AutoTodos and saves them in the AutoTodos store. Invokes
  // `callback` on completion indicating whether the generation was successful.
  void GenerateFirstPartyAutoTodos(AutoTodosStore::OperationCallback callback);

  // Returns generation metadata (last generation time and error state) for
  // First Party Auto Todos.
  AutoTodosGenerationMetadata GetFirstPartyGenerationMetadata() const;

  // Returns generation metadata (last generation time and error state) for
  // Third Party Auto Todos.
  AutoTodosGenerationMetadata GetThirdPartyGenerationMetadata() const;

  // Generates tab-based todos and saves them in the AutoTodos store. Invokes
  // `callback` on completion indicating whether the generation was successful.
  void GenerateTabBasedTodos(
      std::vector<base::WeakPtr<content::WebContents>> tabs,
      AutoTodosStore::OperationCallback callback);

  // Returns true if a First Party Auto Todos generation request is in flight.
  bool IsGeneratingFirstPartyAutoTodos() const;

  using GetAutoTodosCallback =
      base::OnceCallback<void(std::vector<AutoTodoEntry>)>;
  // Returns all stored AutoTodos.
  void GetAutoTodos(GetAutoTodosCallback callback) const;

  // Updates a todo item in the AutoTodos store. Designed to be called with a
  // single complete todo item from the UI.
  void UpdateAutoTodo(AutoTodoEntry item,
                      AutoTodosStore::OperationCallback callback);

  // Deletes a third-party todo item matching the given tab ID from the
  // AutoTodos store.
  void DeleteAutoTodoByTabId(int64_t tab_id,
                             AutoTodosStore::OperationCallback callback);

  // Clears all 1P Auto Todos from the AutoTodos store.
  void ClearFirstPartyAutoTodos(AutoTodosStore::OperationCallback callback);

  // Clears all 3P Auto Todos from the AutoTodos store.
  void ClearThirdPartyAutoTodos(AutoTodosStore::OperationCallback callback);

  // Stores or updates a todo feedback item in the in-memory cache.
  void SetTodoFeedback(
      browser::context_hub::mojom::AutoTodoItemFeedbackPtr feedback);
  // Deletes a todo feedback item by id from the in-memory cache.
  void DeleteTodoFeedback(const std::string& id);
  // Clears all todo feedback items from the in-memory cache.
  void ClearTodoFeedbacks();
  // Returns all cached todo feedback items.
  std::vector<browser::context_hub::mojom::AutoTodoItemFeedbackPtr>
  GetTodoFeedbacks() const;

  // Fishfood Topic feedback, persisted in the
  // prefs::kContextHubTopicsFishfoodFeedback profile pref so ratings survive
  // tab closure and browser restarts. The pref is cleared on service creation
  // when features::kTopicsFishfoodFeedback is disabled.
  //
  // Stores or replaces the feedback for the Topic identified by `feedback->id`.
  // Overwrites `feedback->snapshot->time_rated` with the current time.
  void SetTopicFeedback(browser::context_hub::mojom::TopicFeedbackPtr feedback);
  // Deletes the feedback for `topic_id`, if any.
  void DeleteTopicFeedback(const std::string& topic_id);
  // Deletes all Topic feedback.
  void ClearTopicFeedbacks();
  // Returns all stored Topic feedback, ordered by topic id. Entries whose
  // required fields fail to deserialize are omitted; see
  // topics/topic_feedback_conversions.h.
  std::vector<browser::context_hub::mojom::TopicFeedbackPtr> GetTopicFeedbacks()
      const;

  using GroupTabsCallback =
      base::OnceCallback<void(std::vector<TabGroupEntry> groups,
                              std::vector<TabData> ungrouped_tabs,
                              std::string text_response)>;
  // Groups tabs based on the provided `tabs` list.
  void GroupTabs(std::vector<TabData> tabs,
                 const std::string& user_command,
                 GroupTabsCallback callback);

  // Adds a tab group chat history turn to the cache.
  void AddTabGroupChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::Role role,
      std::string_view message_content);
  // Returns all tab group chat history turns stored in the LRU cache in
  // chronological order (oldest to newest).
  std::vector<optimization_guide::proto::ChatHistoryTurn>
  GetTabGroupChatHistory() const;
  // Clears all tab group chat history turns from the LRU cache.
  void ClearTabGroupChatHistory();

  // Must be called when the user clicks "Create groups", by whichever path
  // performs the confirmation. When `groups_created` is true (at least one
  // group was actually created) and the conversation contains a user turn,
  // hands the chat history to preference refinement (one model call, best
  // effort), then clears the session's chat history and deletes all unconfirmed
  // tab group suggestions, running `done` upon completion.
  void FinishTabGroupSession(bool groups_created, base::OnceClosure done);

  // Auto Tab Groups preferences: a short markdown document, written by the
  // user or distilled by the model, that shapes grouping decisions. The
  // built-in defaults are never persisted: a stored document always wins over
  // them, so changing the defaults in a later release cannot overwrite what a
  // user (or refinement) saved.
  //
  // Returns the stored document, or the default preferences when nothing is
  // stored.
  std::string GetEffectiveAutoTabGroupsPreferences() const;
  // Stores the trimmed `text` in the profile pref; empty text resets to the
  // defaults. Returns false, without storing or notifying, when the text is
  // longer than `kMaxAutoTabGroupsPreferencesLength` bytes. Observers receive
  // the effective text.
  bool SetAutoTabGroupsPreferences(std::string_view text);

  // Adds a memory bank chat history turn to the cache, along with any
  // citations associated with the turn.
  void AddMemoryBankChatHistoryTurn(
      optimization_guide::proto::ChatHistoryTurn::Role role,
      std::string_view message_content,
      std::vector<MemoryBankChatCitation> citations = {});
  // Returns all memory bank chat history turns stored in the LRU cache in
  // chronological order (oldest to newest).
  std::vector<MemoryBankChatHistoryTurn> GetMemoryBankChatHistory() const;
  // Clears all memory bank chat history turns from the LRU cache.
  void ClearMemoryBankChatHistory();

  // Sets the pending memory bank entry waiting to be saved by the user, along
  // with an optional weak pointer to the source WebContents for tab entries.
  void SetPendingMemoryBankEntry(
      MemoryBankEntry entry,
      base::WeakPtr<content::WebContents> web_contents = nullptr);

  // Retrieves the current pending memory bank entry, if present.
  std::optional<MemoryBankEntry> GetPendingMemoryBankEntry() const;

  // Commits the current pending memory bank entry to the memory bank with the
  // provided tags, note, and collection, and clears the pending entry.
  bool SavePendingMemoryBankEntry(
      std::vector<std::string> tags = {},
      std::optional<std::string> note = std::nullopt,
      std::optional<std::string> collection = std::nullopt);

  // Memory bank wrappers that forward operations to the underlying storage
  // backend.
  // Saves an entry in the memory bank. If the entry is a tab and `web_contents`
  // matches the entry's URL, page content (APC) is extracted from
  // `web_contents` and saved in `selected_text`.
  void SaveMemoryBankEntry(
      MemoryBankEntry entry,
      MemoryBank::OperationCompleteCallback callback,
      base::WeakPtr<content::WebContents> web_contents = nullptr);
  // Updates an entry in the memory bank with new tags, note, and collection.
  void UpdateMemoryBankEntryAnnotations(
      int64_t id,
      std::vector<std::string> tags,
      std::optional<std::string> note,
      std::optional<std::string> collection,
      MemoryBank::OperationCompleteCallback callback);
  // Deletes an entry from the memory bank.
  void DeleteEntries(base::span<const int64_t> ids,
                     MemoryBank::OperationCompleteCallback callback);
  // Returns all entries from the memory bank.
  void GetAllEntries(MemoryBank::GetEntriesCallback callback) const;
  // Returns entries for the given IDs from the memory bank.
  void GetEntriesByIds(base::span<const int64_t> ids,
                       MemoryBank::GetEntriesCallback callback) const;
  // Returns all unique tags from the memory bank.
  void GetAllMemoryBankTags(MemoryBank::GetStringsCallback callback) const;
  // Returns all unique collections from the memory bank.
  void GetAllMemoryBankCollections(
      MemoryBank::GetStringsCallback callback) const;
  // Returns memory bank entries semantically related to `query`, ordered by
  // descending relevance and capped at `features::kMaxMemoryBankSearchResults`.
  void SearchMemoryBankEntries(std::string query,
                               MemoryBank::GetEntriesCallback callback);

  using GetTabGroupsCallback =
      base::OnceCallback<void(std::vector<TabGroupEntry>)>;
  // Returns all stored tab groups.
  void GetTabGroups(GetTabGroupsCallback callback) const;
  // Deletes all stored tab groups.
  void DeleteAllTabGroups(base::OnceClosure callback);
  // Replaces all stored (unconfirmed) tab groups with `groups`.
  void ReplaceTabGroups(std::vector<TabGroupEntry> groups,
                        base::OnceClosure callback);

  using MemoryBankChatCallback =
      base::OnceCallback<void(std::optional<std::string> response,
                              std::vector<MemoryBankChatCitation> citations)>;
  // Executes a memory bank chat request for the specified memory bank entry
  // IDs. If `save_to_history` is true, the request and response are saved to
  // memory bank chat history.
  void ExecuteMemoryBankChat(base::span<const int64_t> entry_ids,
                             const std::string& user_command,
                             bool save_to_history,
                             MemoryBankChatCallback callback);

  using SmartSearchCallback = base::OnceCallback<void(
      const std::vector<personal_context::proto::SmartSearchItem>& results)>;
  // Executes the provided natural language query to search across Drive
  // artifacts.
  void ExecuteSmartSearch(const std::string& query,
                          SmartSearchCallback callback);

  // Runs `callback` with the Project Resume cards of the signed-in account;
  // see `ProjectResumeFetcher::Fetch()`. Runs `callback` with an empty result
  // if Project Resume is disabled.
  void FetchProjectResume(
      bool force_refresh,
      base::OnceCallback<void(ProjectResumeFetchResult)> callback);

  using ConfirmAllTabGroupsCallback =
      base::OnceCallback<void(bool success,
                              std::vector<base::Uuid> added_group_guids)>;
  // Commits all unconfirmed tab groups to Chrome's native TabGroupSyncService
  // as confirmed groups and clears in-memory storage.
  void ConfirmAllTabGroups(ConfirmAllTabGroupsCallback callback);
  // Returns all confirmed tab groups for the current profile.
  std::vector<TabGroupEntry> GetConfirmedTabGroups() const;
  // Returns the confirmed tab group for the given group_guid.
  std::optional<TabGroupEntry> GetConfirmedTabGroup(
      const base::Uuid& group_guid) const;
  // Returns the local tab group ID for the confirmed group with the given
  // group_guid.
  std::optional<tab_groups::LocalTabGroupID> GetLocalGroupIdForConfirmedGroup(
      const base::Uuid& group_guid) const;
  // Removes the confirmed tab group with the specified group_guid.
  // Returns true if the group was found and removed, false otherwise.
  bool RemoveConfirmedTabGroup(const base::Uuid& group_guid);
  // Removes all confirmed tab groups.
  bool RemoveAllConfirmedTabGroups();
  // Connects a local tab group to the confirmed tab group with group_guid.
  void ConnectLocalTabGroup(const base::Uuid& group_guid,
                            const tab_groups::LocalTabGroupID& local_id);

  void SetImageFetcherForTesting(
      std::unique_ptr<image_fetcher::ImageFetcher> image_fetcher);

  base::WeakPtr<ContextHubService> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  // Implements `SetAutoTabGroupsPreferences()` (`kUser`) and the refinement
  // write path (`kRefinement`); reports `source` to observers.
  bool StoreAutoTabGroupsPreferences(
      std::string_view text,
      browser::context_hub::mojom::PreferencesChangeSource source);

  // Attempts to generate 1P AutoTodos if eligible and not already in flight.
  void MaybeTriggerFirstPartyAutoTodosGeneration();

  // Triggered periodically by `first_party_auto_todos_timer_` to generate 1P
  // AutoTodos.
  void OnFirstPartyAutoTodosTimerTriggered();

  // Builds the search URL for a Search History `query` using the profile's
  // default search provider. Returns an empty GURL when the default search
  // provider is not Google (or is unavailable), in which case the reference
  // should not be surfaced.
  GURL BuildGoogleSearchUrl(std::string_view query) const;

  // Adds a TabGroupEntry to TabGroupSyncService and returns its SavedTabGroup
  // GUID if successful, or std::nullopt if conversion failed.
  std::optional<base::Uuid> AddTabGroupToSyncService(
      const TabGroupEntry& entry);

  // Adds multiple TabGroupEntries to TabGroupSyncService and returns the added
  // GUIDs.
  std::vector<base::Uuid> AddTabGroupsToSyncService(
      base::span<const TabGroupEntry> entries);

  // Handles the async response when APC is extracted for SaveMemoryBankEntry.
  void OnPageContentExtractedForSaveMemoryBankEntry(
      MemoryBankEntry entry,
      base::WeakPtr<content::Page> page,
      MemoryBank::OperationCompleteCallback callback,
      std::optional<page_content_annotations::ExtractedPageContentResult>
          result);

  // Returns true if the passage embedder, database backend, and model metadata
  // are ready to compute and store memory bank embeddings.
  bool CanComputeMemoryBankEmbeddings();

  // Computes and stores passage embeddings for `entry` if the embedder and the
  // database backend are available. Replaces any in-flight job for the entry.
  void ComputeMemoryBankEmbeddings(const MemoryBankEntry& entry);

  // Chain that backfills embeddings for entries that have none, triggered once
  // the embedder metadata is available.
  void OnMemoryBankEmbeddingsVersionSet(bool success);
  void OnMemoryBankEntryIdsWithoutEmbeddingsFetched(std::vector<int64_t> ids);
  void OnMemoryBankEntriesFetchedForEmbeddings(
      std::vector<MemoryBankEntry> entries);

  // Recomputes embeddings for image entries when their user annotations change.
  void OnMemoryBankEntriesFetchedForAnnotationUpdate(
      int64_t id,
      std::vector<MemoryBankEntry> entries);

  // Enqueues an on-device visual captioning job for `entry` (replacing any
  // queued or running job for the entry) and starts the queue if idle. Returns
  // false if image captioning is disabled or unavailable for `entry`.
  bool MaybeEnqueueImageCaptionJob(const MemoryBankEntry& entry);

  // Starts the next queued image captioning job if none is currently running.
  // Jobs run one at a time since the on-device model handles one request at a
  // time and each caption can take several seconds on CPU-only devices.
  void MaybeStartNextImageCaptionJob();

  // Handles the async response when an on-device visual caption is generated
  // (or falls back to an empty string) for an image `entry`.
  void OnImageCaptionGenerated(MemoryBankEntry entry, std::string caption);

  // Starts a passage embedding computation job for `entry_id` with `passages`.
  void StartMemoryBankEmbeddingJob(int64_t entry_id,
                                   std::vector<std::string> passages);

  // Handles the async response from the embedder for `entry_id`.
  void OnMemoryBankEmbeddingsComputed(
      int64_t entry_id,
      std::vector<std::string> passages,
      std::vector<passage_embeddings::Embedding> embeddings,
      uint64_t job_id,
      passage_embeddings::ComputeEmbeddingsStatus status);

  // Handles the embedder's response for a `SearchMemoryBankEntries()` query.
  void OnMemoryBankQueryEmbeddingComputed(
      MemoryBank::GetEntriesCallback callback,
      std::vector<std::string> query_passages,
      std::vector<passage_embeddings::Embedding> query_embeddings,
      uint64_t job_id,
      passage_embeddings::ComputeEmbeddingsStatus status);

  // Callback invoked when all tab groups are fetched from the store to confirm
  // them into TabGroupSyncService.
  void OnAllTabGroupsFetchedForConfirmation(
      ConfirmAllTabGroupsCallback callback,
      std::vector<TabGroupEntry> groups);

  // Callback invoked when memory bank entries are fetched for a chat request.
  void OnMemoryBankEntriesFetched(const std::string& user_command,
                                  bool save_to_history,
                                  MemoryBankChatCallback callback,
                                  std::vector<MemoryBankEntry> entries);

  // Attaches the fetched PNG-encoded image bytes to the image memory bank
  // entries of `request`, then dispatches the chat request.
  void OnMemoryBankChatImagesFetched(
      std::vector<MemoryBankEntry> entries,
      optimization_guide::proto::ContextHubRequest request,
      bool save_to_history,
      MemoryBankChatCallback callback,
      const std::vector<FetchedChatImage>& fetched_images);

  // Dispatches the prepared memory bank chat request to the remote model
  // executor.
  void DispatchMemoryBankChatRequest(
      std::vector<MemoryBankEntry> entries,
      const optimization_guide::proto::ContextHubRequest& request,
      bool save_to_history,
      MemoryBankChatCallback callback);

  // Generates tab groups based on the provided `tabs` and invokes `callback`
  // with the resulting groups and any ungrouped tabs.
  void GenerateTabGroups(std::vector<TabData> tabs,
                         const std::string& user_command,
                         GroupTabsCallback callback);

  // Asks the model to distill durable preferences from `history`, the chat
  // history of one completed session (the user has just created the groups).
  // At most one refinement is in flight at a time; a second request while one
  // is pending is dropped.
  void RefineAutoTabGroupsPreferences(
      std::vector<optimization_guide::proto::ChatHistoryTurn> history);

  // Handles the refinement result. `generation` is the value of
  // `auto_tab_groups_preferences_generation_` when the request was sent; a
  // result computed against an older document than the one the user has since
  // saved or reset is discarded. Errors are dropped silently (no retries).
  void HandleAutoTabGroupsPreferenceRefinementResult(
      uint64_t generation,
      optimization_guide::OptimizationGuideModelExecutionResult result,
      std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry);

  // Handles the async response when all auto todos are fetched to populate
  // existing first party todos in the CMS request.
  void OnCachedFirstPartyAutoTodosFetched(
      std::vector<AutoTodoEntry> stored_todos);

  // Dispatches a personal context fetch for 1P AutoTodos with the given request
  // metadata and exponential backoff retry state.
  void ExecuteFirstPartyAutoTodosFetch(
      personal_context::proto::AutoTodosRequest request_metadata,
      std::unique_ptr<net::BackoffEntry> backoff);

  // Handles the async response from the AutoTodos fetch.
  void OnFirstPartyAutoTodosFetched(
      personal_context::proto::AutoTodosRequest request_metadata,
      std::unique_ptr<net::BackoffEntry> backoff,
      personal_context::FetchContextResult result);

  // Handles the async response from the SmartSearch fetch.
  void OnSmartSearchFetched(SmartSearchCallback callback,
                            personal_context::FetchContextResult result);

  // Cleans up First Party Auto Todos generation state, notifies observers, and
  // invokes any pending completion callbacks.
  void FinishFirstPartyAutoTodosGeneration(bool success);

  // Handles the async response when all auto todos are fetched to filter tabs
  // for tab-based todos generation.
  void OnAllAutoTodosFetchedForTabBasedTodos(
      std::vector<base::WeakPtr<content::WebContents>> tabs,
      AutoTodosStore::OperationCallback callback,
      std::vector<AutoTodoEntry> stored_todos);

  // Handles the async response when APC is fetched for tabs.
  void OnTabContextsFetched(
      std::vector<
          std::pair<TabData,
                    std::optional<optimization_guide::proto::PageContext>>>
          tab_contexts);

  // Dispatches pending tab-based todos MES requests up to the concurrency
  // limit.
  void ProcessNextTabBasedTodosMesBatch();

  // Handles a single MES response for a tab in tab-based todos generation.
  void OnTabBasedTodosMesResponseReceived(
      int64_t tab_id,
      base::Time last_active_time,
      optimization_guide::OptimizationGuideModelExecutionResult result,
      std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry);

  // Cleans up tab-based todos generation state and invokes the completion
  // callback.
  void FinishTabBasedTodosGeneration(bool success);

  // Handles the result of the model execution from `GenerateTabGroups`.
  void HandleTabGroupModelExecutionResult(
      std::vector<TabData> tabs,
      GroupTabsCallback callback,
      optimization_guide::OptimizationGuideModelExecutionResult result,
      std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry);

  // Handles the result of the model execution from `ExecuteMemoryBankChat`.
  void HandleMemoryBankChatModelExecutionResult(
      const std::vector<MemoryBankEntry>& entries,
      const std::string& user_command,
      bool save_to_history,
      MemoryBankChatCallback callback,
      optimization_guide::OptimizationGuideModelExecutionResult result,
      std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry);

  const raw_ref<Profile> profile_;
  const raw_ref<signin::IdentityManager> identity_manager_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  const raw_ref<personal_context::PersonalContextService>
      personal_context_service_;
  const raw_ref<optimization_guide::RemoteModelExecutor>
      optimization_guide_remote_model_executor_;
  const raw_ref<tab_groups::TabGroupSyncService> tab_group_sync_service_;
  const raw_ref<page_content_annotations::PageContentExtractionService>
      page_content_extraction_service_;

  // Computes passage embeddings for memory bank entries. May be null if the
  // passage embedder is unavailable.
  const raw_ptr<passage_embeddings::Embedder> embedder_;

  // Metadata of the embeddings model. `std::nullopt` until the model is
  // available.
  std::optional<passage_embeddings::EmbedderMetadata> embedder_metadata_;

  // Indicates if a First Party Auto Todos generation request is in flight.
  // Remains true while waiting for exponential backoff retries via
  // `first_party_auto_todos_retry_timer_`, enforcing that only a single
  // generation flow is active at a time.
  bool is_generating_first_party_auto_todos_ = false;

  // Stores client callbacks waiting for completion of an in-flight
  // `GenerateFirstPartyAutoTodos` request. This allows concurrent requests
  // (e.g. a user click during a background timer fetch) to attach to the
  // in-flight request rather than immediately failing with false.
  std::vector<AutoTodosStore::OperationCallback> pending_first_party_callbacks_;

  // Stores the client's callback during an in-flight `GenerateTabBasedTodos`
  // request while page contexts are being extracted and model execution is
  // pending. Also serves to prevent concurrent tab-based todo generation
  // requests.
  // TODO(crbug.com/543605762): Consider adding a timeout timer to ensure this
  // callback is not held indefinitely if page content extraction stalls.
  AutoTodosStore::OperationCallback pending_tab_todos_callback_;

  // Number of concurrent Model Execution Service (MES) requests currently in
  // flight for tab-based todos generation.
  int active_tab_todos_requests_ = 0;

  // Queue of candidate tabs and their extracted page contexts waiting to be
  // dispatched for model execution.
  std::queue<std::pair<TabData, optimization_guide::proto::PageContext>>
      pending_tab_todos_requests_;

  // Accumulates generated tab-based todos from completed MES requests during an
  // in-flight generation session before batch-saving them to the store.
  std::vector<AutoTodoEntry> generated_tab_todos_;

  using TabGroupChatHistoryTurnId =
      base::IdType64<class TabGroupChatHistoryTurnIdTag>;
  TabGroupChatHistoryTurnId::Generator
      tab_group_chat_history_turn_id_generator_;
  base::LRUCache<TabGroupChatHistoryTurnId,
                 optimization_guide::proto::ChatHistoryTurn>
      tab_group_chat_history_cache_;

  // Incremented on every committed user save or reset so that a refinement
  // result computed against an older document can be discarded.
  uint64_t auto_tab_groups_preferences_generation_ = 0;

  // True while a `PREFERENCE_REFINEMENT` request is pending.
  bool auto_tab_groups_preference_refinement_in_flight_ = false;

  using MemoryBankChatHistoryTurnId =
      base::IdType64<class MemoryBankChatHistoryTurnIdTag>;
  MemoryBankChatHistoryTurnId::Generator
      memory_bank_chat_history_turn_id_generator_;
  base::LRUCache<MemoryBankChatHistoryTurnId, MemoryBankChatHistoryTurn>
      memory_bank_chat_history_cache_;

  // In-memory storage for feedback on Auto Todo items. The key is the ID of the
  // Auto Todo item in question and the value is whether the item was liked or
  // disliked by the user. This cache is to gather teamfood feedback only.
  base::LRUCache<std::string, bool> todo_feedback_cache_;

  // Single pending memory bank entry waiting to be saved by the active WebUI
  // dialog.
  std::optional<MemoryBankEntry> pending_memory_bank_entry_;
  base::WeakPtr<content::WebContents> pending_memory_bank_web_contents_;

  // Backend storage engine for SQLite operations. May be null if DB storage is
  // disabled.
  std::unique_ptr<ContextHubBackend> context_hub_backend_;

  // Guaranteed to be non-null. If features::kMemoryBanks is disabled, this
  // will be a NoOpMemoryBank.
  std::unique_ptr<MemoryBank> memory_bank_;
  // Declared after `memory_bank_` so the observation is reset before the
  // memory bank is destroyed.
  base::ScopedObservation<MemoryBank, MemoryBank::Observer>
      memory_bank_observation_{this};

  // Fetches saved images for Memory Bank Chat and visual caption generation.
  std::unique_ptr<image_fetcher::ImageFetcher> image_fetcher_;

  // Client for on-device multimodal model execution used to caption image
  // memory bank entries before embedding. May be null if unavailable.
  std::unique_ptr<optimization_guide::ModelBrokerClient> model_broker_client_;

  // In-flight image captioning jobs keyed by memory bank entry ID. Declared
  // after `image_fetcher_` and `model_broker_client_` because each job holds
  // references to them.
  base::flat_map<int64_t, std::unique_ptr<ImageCaptionJob>>
      memory_bank_image_caption_jobs_;

  // In-flight embedding jobs keyed by memory bank entry ID. Destroying a job
  // cancels it if it has not started yet. Declared after
  // `context_hub_backend_` since completed jobs write to it.
  base::flat_map<int64_t, passage_embeddings::Embedder::Job>
      memory_bank_embedding_jobs_;

  // In-flight embedding job for the most recent `SearchMemoryBankEntries()`
  // query. Replacing it cancels the previous query's job if it has not started
  // yet.
  std::optional<passage_embeddings::Embedder::Job>
      memory_bank_query_embedding_job_;

  // Reference counts of in-flight `GetMemoryBankEntriesByIds()` lookups
  // triggered by `OnMemoryBankEntryUpdated()`, keyed by entry ID. Erased when
  // the lookup completes, when the entry is deleted, or when embedder metadata
  // changes.
  base::flat_map<int64_t, int> memory_bank_pending_annotation_update_ids_;

  // Declared after `context_hub_backend_`, `memory_bank_image_caption_jobs_`,
  // `memory_bank_embedding_jobs_`, and
  // `memory_bank_pending_annotation_update_ids_` because the provider may
  // notify synchronously when observed.
  base::ScopedObservation<passage_embeddings::EmbedderMetadataProvider,
                          passage_embeddings::EmbedderMetadataObserver>
      embedder_metadata_observation_{this};

  std::unique_ptr<TabGroupStore> tab_group_store_;

  std::unique_ptr<AutoTodosStore> auto_todos_store_;

  // Fetches and caches Project Resume cards. Null if Project Resume is
  // disabled.
  std::unique_ptr<ProjectResumeFetcher> project_resume_fetcher_;

  // Metadata for the most recent First Party Auto Todos generation during the
  // current browser session.
  AutoTodosGenerationMetadata first_party_generation_metadata_;

  // Metadata for the most recent Third Party Auto Todos generation during the
  // current browser session.
  AutoTodosGenerationMetadata third_party_generation_metadata_;

  // Periodic timer that generates and stores 1P AutoTodos during the session.
  base::RepeatingTimer first_party_auto_todos_timer_;

  // Timer used to delay retry attempts for 1P AutoTodos generation. A single
  // timer is sufficient because `is_generating_first_party_auto_todos_`
  // enforces that only one generation request is in flight at a time (and
  // remains true while waiting for backoff), preventing race conditions with
  // concurrent requests.
  base::OneShotTimer first_party_auto_todos_retry_timer_;

#if !BUILDFLAG(IS_ANDROID)
  std::unique_ptr<BrowserTabStripTracker> browser_tab_strip_tracker_;
#endif

  base::ObserverList<Observer> observers_;

  base::WeakPtrFactory<ContextHubService> weak_factory_{this};
};

}  // namespace context_hub

#endif  // CHROME_BROWSER_CONTEXT_HUB_CONTEXT_HUB_SERVICE_H_
