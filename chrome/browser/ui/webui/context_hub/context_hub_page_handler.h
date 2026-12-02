// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_CONTEXT_HUB_CONTEXT_HUB_PAGE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_CONTEXT_HUB_CONTEXT_HUB_PAGE_HANDLER_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "chrome/browser/context_hub/context_hub_service.h"
#include "chrome/browser/context_hub/topics/topics_feedback_exporter.h"
#include "chrome/browser/launchpad/launchpad_service.h"
#include "chrome/browser/launchpad/launchpad_task.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/context_hub/record_replay/skill_recording_service.h"  // nogncheck
#endif

class GURL;
class Profile;

namespace content {
class WebContents;
}  // namespace content

namespace context_hub {
#if !BUILDFLAG(IS_ANDROID)
struct RecordedAction;
struct RecordingArtifacts;
#endif
struct TabGroupEntry;
}  // namespace context_hub

namespace favicon_base {
struct FaviconRawBitmapResult;
}  // namespace favicon_base

class ContextHubPageHandler
    : public browser::context_hub::mojom::PageHandler,
#if !BUILDFLAG(IS_ANDROID)
      public context_hub::SkillRecordingService::Observer,
#endif
      public context_hub::ContextHubService::Observer,
      public launchpad::LaunchpadService::Observer {
 public:
  class TabProvider {
   public:
    virtual ~TabProvider() = default;
    virtual std::vector<content::WebContents*> GetTabs() = 0;
    virtual std::vector<content::WebContents*> GetUngroupedTabs() = 0;
    virtual void SwitchToTab(int64_t tab_id) = 0;
    virtual void CloseTab(int64_t tab_id) = 0;
    virtual bool ConfirmTabGroups(
        base::span<const context_hub::TabGroupEntry> groups) = 0;
    virtual void RemoveGroupFromTabstripIfOpen(
        const base::Uuid& saved_guid) = 0;
    virtual void UngroupGroupFromTabstripIfOpen(
        const base::Uuid& saved_guid) = 0;
    virtual bool OpenUrlsInTabGroup(const std::string& group_label,
                                    base::span<const GURL> urls);
    virtual void OpenTopic(
        browser::context_hub::mojom::TopicIdOrUrlPtr topic_id_or_url);

#if !BUILDFLAG(IS_ANDROID)
    // Resolves `topic_id_or_url` into the Context Hub topic URL it refers to,
    // either directly, or by building a topic details URL from the topic id.
    // Returns an empty GURL if the argument is missing, or does not resolve to
    // a valid Context Hub topic URL, reporting a bad message if the caller is
    // handling an incoming mojo message.
    static GURL ResolveTopicUrl(
        const browser::context_hub::mojom::TopicIdOrUrlPtr& topic_id_or_url);
#endif
  };

  ContextHubPageHandler(
      mojo::PendingRemote<browser::context_hub::mojom::Page> page,
      mojo::PendingReceiver<browser::context_hub::mojom::PageHandler> receiver,
      Profile* profile,
      content::WebContents* web_contents,
      std::unique_ptr<TabProvider> tab_provider = nullptr);
  ~ContextHubPageHandler() override;

  ContextHubPageHandler(const ContextHubPageHandler&) = delete;
  ContextHubPageHandler& operator=(const ContextHubPageHandler&) = delete;

  // context_hub::ContextHubService::Observer:
  void OnAutoTodosChanged(
      base::span<const context_hub::AutoTodoEntry> entries) override;
  void OnFirstPartyAutoTodosGenerationStateChanged(bool is_generating) override;
  void OnThirdPartyAutoTodosGenerationStateChanged(bool is_generating) override;
  void OnMemoryBankEntryAdded(
      const context_hub::MemoryBankEntry& entry) override;
  void OnMemoryBankEntryUpdated(
      int64_t id,
      const std::vector<std::string>& tags,
      const std::optional<std::string>& note,
      const std::optional<std::string>& collection) override;
  void OnMemoryBankEntriesDeleted(const std::vector<int64_t>& ids) override;
  void OnAutoTabGroupsPreferencesChanged(
      const std::string& effective_text,
      browser::context_hub::mojom::PreferencesChangeSource source) override;

  // browser::context_hub::mojom::PageHandler:
  void GenerateFirstPartyAutoTodos(
      GenerateFirstPartyAutoTodosCallback callback) override;
  void GenerateTabBasedTodos(GenerateTabBasedTodosCallback callback) override;
  void GetAutoTodos(GetAutoTodosCallback callback) override;
  void UpdateAutoTodo(const context_hub::AutoTodoEntry& todo,
                      UpdateAutoTodoCallback callback) override;
  void ClearFirstPartyAutoTodos(
      ClearFirstPartyAutoTodosCallback callback) override;
  void ClearThirdPartyAutoTodos(
      ClearThirdPartyAutoTodosCallback callback) override;
  void SetTodoFeedback(
      browser::context_hub::mojom::AutoTodoItemFeedbackPtr feedback,
      SetTodoFeedbackCallback callback) override;
  void DeleteTodoFeedback(const std::string& id,
                          DeleteTodoFeedbackCallback callback) override;
  void ClearTodoFeedbacks(ClearTodoFeedbacksCallback callback) override;
  void GetTodoFeedbacks(GetTodoFeedbacksCallback callback) override;
  void GetSaveToMemoryBankContext(
      GetSaveToMemoryBankContextCallback callback) override;
  void GetAllMemoryBankEntries(
      GetAllMemoryBankEntriesCallback callback) override;
  void SearchMemoryBankEntries(
      const std::string& query,
      SearchMemoryBankEntriesCallback callback) override;
  void DeleteMemoryBankEntries(
      const std::vector<int64_t>& ids,
      DeleteMemoryBankEntriesCallback callback) override;
  void SaveMemoryBankEntry(
      browser::context_hub::mojom::MemoryBankEntryAnnotationsPtr annotations,
      SaveMemoryBankEntryCallback callback) override;
  void GetAllMemoryBankTags(GetAllMemoryBankTagsCallback callback) override;
  void GetAllMemoryBankCollections(
      GetAllMemoryBankCollectionsCallback callback) override;
  void UpdateMemoryBankEntryAnnotations(
      int64_t id,
      browser::context_hub::mojom::MemoryBankEntryAnnotationsPtr annotations,
      UpdateMemoryBankEntryAnnotationsCallback callback) override;
  void UploadMemoryBankEntries(
      const std::vector<context_hub::MemoryBankEntry>& entries,
      UploadMemoryBankEntriesCallback callback) override;
  void GetTabs(GetTabsCallback callback) override;
  void RetrieveAndGroupTabs(const std::string& user_command,
                            RetrieveAndGroupTabsCallback callback) override;
  void GetExistingTabGroupsAndChats(
      GetExistingTabGroupsAndChatsCallback callback) override;
  void SwitchToTab(int64_t tab_id) override;
  void CloseTab(int64_t tab_id) override;
  void ClearTabGroups(ClearTabGroupsCallback callback) override;
  void ReplaceTabGroups(
      std::vector<browser::context_hub::mojom::TabGroupPtr> groups,
      ReplaceTabGroupsCallback callback) override;
  void ClearTabGroupChatHistory(
      ClearTabGroupChatHistoryCallback callback) override;
  void GetAutoTabGroupsPreferences(
      GetAutoTabGroupsPreferencesCallback callback) override;
  void SetAutoTabGroupsPreferences(
      const std::string& text,
      SetAutoTabGroupsPreferencesCallback callback) override;
  void AskGeminiWithContext(const std::string& user_command,
                            const std::vector<int64_t>& memory_bank_entry_ids,
                            bool save_to_history,
                            AskGeminiWithContextCallback callback) override;
  void GetMemoryBankChatHistory(
      GetMemoryBankChatHistoryCallback callback) override;
  void ClearMemoryBankChatHistory(
      ClearMemoryBankChatHistoryCallback callback) override;
  void ConfirmAllTabGroups(ConfirmAllTabGroupsCallback callback) override;
  void GetConfirmedTabGroups(GetConfirmedTabGroupsCallback callback) override;
  void RemoveConfirmedTabGroup(
      const base::Uuid& saved_guid,
      RemoveConfirmedTabGroupCallback callback) override;
  void CloseConfirmedTabGroup(const base::Uuid& saved_guid,
                              CloseConfirmedTabGroupCallback callback) override;
  void RemoveAllConfirmedTabGroups(
      RemoveAllConfirmedTabGroupsCallback callback) override;
  void ExecuteSmartSearch(const std::string& query,
                          ExecuteSmartSearchCallback callback) override;
  void OpenUrlsInTabGroup(const std::string& group_label,
                          const std::vector<GURL>& urls,
                          OpenUrlsInTabGroupCallback callback) override;
  void GetTopics(GetTopicsCallback callback) override;
  void GetTopic(const std::string& id, GetTopicCallback callback) override;
  void GetTopicPageImageUrl(const GURL& page_url,
                            GetTopicPageImageUrlCallback callback) override;
  void GetTopicPageFaviconColor(
      const GURL& page_url,
      GetTopicPageFaviconColorCallback callback) override;
  void OpenTopic(
      browser::context_hub::mojom::TopicIdOrUrlPtr topic_id_or_url) override;
  void OpenGlicPanel(const std::vector<std::string>& prompts) override;
  void SetTopicFeedback(browser::context_hub::mojom::TopicFeedbackPtr feedback,
                        SetTopicFeedbackCallback callback) override;
  void DeleteTopicFeedback(const std::string& topic_id,
                           DeleteTopicFeedbackCallback callback) override;
  void GetTopicFeedbacks(GetTopicFeedbacksCallback callback) override;
  void ClearTopicFeedbacks(ClearTopicFeedbacksCallback callback) override;
  void GetTopicsFeedbackExportPreview(
      int32_t window_days,
      GetTopicsFeedbackExportPreviewCallback callback) override;
  void GenerateTopicsFeedbackBundle(
      browser::context_hub::mojom::TopicsFeedbackExportOptionsPtr options,
      GenerateTopicsFeedbackBundleCallback callback) override;
  void RunTodoTask(const std::string& prompt,
                   RunTodoTaskCallback callback) override;
  void OpenContextHubPage(OpenContextHubPageCallback callback) override;
  void OpenWebUrl(const GURL& url, OpenWebUrlCallback callback) override;
  void CopyAttachmentsToClipboard(
      std::vector<browser::context_hub::mojom::MemoryBankFileAttachmentPtr>
          files,
      CopyAttachmentsToClipboardCallback callback) override;
  void GetBrowseMemoryBanksShortcut(
      GetBrowseMemoryBanksShortcutCallback callback) override;
  void GetSuggestedBrowseMemoryBanksShortcut(
      GetSuggestedBrowseMemoryBanksShortcutCallback callback) override;
  void SetBrowseMemoryBanksShortcut(
      const std::string& shortcut,
      SetBrowseMemoryBanksShortcutCallback callback) override;
  void StartSkillRecording() override;
  void StopSkillRecording() override;
  void GenerateSkillFromRecording(
      GenerateSkillFromRecordingCallback callback) override;
  void GetSkillRecordingState(GetSkillRecordingStateCallback callback) override;
  void CloseRecordReplaySidePanel() override;
  void GenerateTasks(GenerateTasksCallback callback) override;
  void GetTasks(GetTasksCallback callback) override;

 private:
  // launchpad::LaunchpadService::Observer:
  void OnTasksChanged(
      base::span<const launchpad::LaunchpadTask> tasks) override;
  void OnTasksGenerationStateChanged(
      const launchpad::TasksGenerationMetadata& metadata) override;

#if !BUILDFLAG(IS_ANDROID)
  // context_hub::SkillRecordingService::Observer:
  void OnTranscriptUpdate(const std::string& text,
                          base::TimeDelta timestamp,
                          bool is_final) override;
  void OnRecordingStarted() override;
  void OnActionUpdated(size_t action_index,
                       const context_hub::RecordedAction& action) override;
  void OnRecordingStopped(
      const context_hub::RecordingArtifacts& artifacts) override;
  void OnSkillRecordingServiceShuttingDown() override;
#endif

  // Gathers the Topics, history visits since `window_start`, unresolvable
  // Topic count and stored feedback the fishfood feedback export is built
  // from, then runs `callback`. `callback` is dropped if this handler is
  // destroyed first.
  void FetchTopicsFeedbackExportData(
      base::Time window_start,
      base::OnceCallback<void(context_hub::TopicsFeedbackExportData)> callback);

  // Replies to a `GetTopicPageFaviconColor()` call with the dominant color of
  // the favicon in `result`, computed off the UI thread, or null if there is
  // no favicon.
  void OnTopicPageFaviconLoaded(
      GetTopicPageFaviconColorCallback callback,
      const favicon_base::FaviconRawBitmapResult& result);

#if !BUILDFLAG(IS_ANDROID)
  void OnCopyAttachmentsToClipboardWritten(
      CopyAttachmentsToClipboardCallback callback,
      std::vector<std::pair<std::string, base::FilePath>> written_files);

  // Resolves `callback` with `skill_instructions`, then closes the Record &
  // Replay side panel (if showing) and opens the Glic side panel in a new
  // conversation pre-populated with `skill_instructions` when Skills and Glic
  // are enabled.
  void OnSkillGeneratedForGlic(GenerateSkillFromRecordingCallback callback,
                               std::optional<std::string> skill_instructions);
#endif

  mojo::Remote<browser::context_hub::mojom::Page> page_;
  mojo::Receiver<browser::context_hub::mojom::PageHandler> receiver_;
  base::ScopedObservation<context_hub::ContextHubService,
                          context_hub::ContextHubService::Observer>
      service_observation_{this};
  base::ScopedObservation<launchpad::LaunchpadService,
                          launchpad::LaunchpadService::Observer>
      launchpad_service_observation_{this};
#if !BUILDFLAG(IS_ANDROID)
  base::ScopedObservation<context_hub::SkillRecordingService,
                          context_hub::SkillRecordingService::Observer>
      skill_recording_service_observation_{this};
#endif
  std::unique_ptr<TabProvider> tab_provider_;
  raw_ptr<Profile> profile_;
  raw_ptr<content::WebContents> web_contents_;
  // Tracks in-flight HistoryService journey queries. Destroying it cancels
  // their replies, so a query outliving this handler is dropped.
  base::CancelableTaskTracker topics_task_tracker_;
  // Tracks in-flight favicon lookups. Destroying it cancels their replies, so a
  // lookup outliving this handler is dropped.
  base::CancelableTaskTracker favicon_task_tracker_;
  base::WeakPtrFactory<ContextHubPageHandler> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_CONTEXT_HUB_CONTEXT_HUB_PAGE_HANDLER_H_
