// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/context_hub_service.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/barrier_callback.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_is_test.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/power_monitor/power_monitor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/context_hub/auto_todos/auto_todo_entry.h"
#include "chrome/browser/context_hub/auto_todos/auto_todos_store.h"
#include "chrome/browser/context_hub/features.h"
#include "chrome/browser/context_hub/image_caption_job.h"
#include "chrome/browser/context_hub/memory_bank/memory_bank.h"
#include "chrome/browser/context_hub/memory_bank/memory_bank_entry.h"
#include "chrome/browser/context_hub/prefs.h"
#include "chrome/browser/context_hub/project_resume/project_resume_fetcher.h"
#include "chrome/browser/context_hub/project_resume/project_resume_store.h"
#include "chrome/browser/context_hub/storage/context_hub_backend.h"
#include "chrome/browser/context_hub/tab_group_store/tab_group_entry.h"
#include "chrome/browser/context_hub/tab_group_store/tab_group_entry_conversions.h"
#include "chrome/browser/context_hub/tab_group_store/tab_group_store.h"
#include "chrome/browser/context_hub/topics/topic_feedback_conversions.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_tab_visit_tracker.h"
#include "chrome/browser/image_fetcher/image_decoder_impl.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-features.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom.h"
#include "components/image_fetcher/core/image_fetcher.h"
#include "components/image_fetcher/core/image_fetcher_impl.h"
#include "components/image_fetcher/core/request_metadata.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/core/model_execution/optimization_guide_model_execution_error.h"
#include "components/optimization_guide/core/model_execution/remote_model_executor.h"
#include "components/optimization_guide/core/model_quality/model_quality_log_entry.h"
#include "components/optimization_guide/core/optimization_guide_util.h"
#include "components/optimization_guide/proto/features/context_hub.pb.h"
#include "components/page_content_annotations/content/page_content_extraction_service.h"
#include "components/page_content_annotations/core/page_content_extraction_types.h"
#include "components/page_content_annotations/core/simple_page_content_verbalization.h"
#include "components/passage_embeddings/core/passage_embeddings_features.h"
#include "components/passage_embeddings/core/passage_embeddings_types.h"
#include "components/personal_context/core/personal_context_service.h"
#include "components/personal_context/proto/features/auto_todos.pb.h"
#include "components/personal_context/proto/features/smart_search.pb.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/saved_tab_groups/public/types.h"
#include "components/search_engines/search_engine_type.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/base/persistent_repeating_timer.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "net/base/backoff_entry.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "skia/ext/image_operations.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/tab_list/tab_removed_reason.h"
#include "chrome/browser/ui/browser_tab_strip_tracker.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#endif

namespace context_hub {

// Holds the PNG-encoded image bytes fetched for one or more memory bank chat
// entry items that share the same image URL.
struct FetchedChatImage {
  std::vector<size_t> entry_indices;
  std::optional<std::vector<uint8_t>> png_bytes;
};

namespace {

// Maximum number of parallel MES requests for tab-based todos generation.
// Matches the execution limit for ModelBasedCapabilityKey::kContextHub in
// components/optimization_guide/core/model_execution/model_execution_manager.cc.
constexpr int kMaxConcurrentMesRequests = 10;

constexpr net::NetworkTrafficAnnotationTag
    kMemoryBankImageFetchTrafficAnnotation =
        net::DefineNetworkTrafficAnnotation(
            "context_hub_memory_bank_image_fetch",
            R"(
        semantics {
          sender: "Context Hub Memory Bank"
          description:
            "Fetches an image from an HTTP/HTTPS URL that the user previously "
            "saved to their Memory Bank, so the image can be included as "
            "visual context when the user asks a question in Memory Bank Chat."
          trigger:
            "User submits a prompt in Memory Bank Chat on chrome://context-hub "
            "while one or more saved image entries are included in the context."
          data:
            "An HTTP GET request to the URL of the image that the user "
            "previously saved to Memory Banks. No additional payload is sent."
          destination: WEBSITE
          internal {
            contacts {
              owners: "//chrome/browser/context_hub/OWNERS"
            }
          }
          user_data {
            type: SENSITIVE_URL
          }
          last_reviewed: "2026-10-08"
        }
        policy {
          cookies_allowed: NO
          setting:
            "This feature is gated behind the MemoryBanks feature flag and "
            "cannot be disabled by settings."
          policy_exception_justification:
            "Not implemented yet (crbug.com/532549697). This feature is "
            "currently experimental and gated behind a feature flag. "
            "Requests made via the profile URLLoaderFactory are still "
            "subject to the URLBlocklist and URLAllowlist enterprise policies."
        })");

// The Auto Tab Groups preferences shown when the user has not stored a
// document of their own. Never persisted; see
// `GetEffectiveAutoTabGroupsPreferences()`.
// TODO(crbug.com/581841564): Drop hardcoding in favor of a localized
// string resource.
constexpr char kDefaultAutoTabGroupsPreferences[] =
    "- Group tabs by task, project or topic, not just by website.\n"
    "- Keep group names short, descriptive and free of personal details.\n"
    "- Reuse my existing groups when new tabs fit.\n"
    "- Only group tabs when you're confident they belong together.";

optimization_guide::proto::MemoryBankEntry ToMemoryBankEntryProto(
    const MemoryBankEntry& entry) {
  optimization_guide::proto::MemoryBankEntry mb_proto;
  mb_proto.set_id(entry.id);
  switch (entry.type) {
    case MemoryBankType::kTab:
      mb_proto.set_type(optimization_guide::proto::MEMORY_BANK_TYPE_TAB);
      break;
    case MemoryBankType::kTextSelection:
      mb_proto.set_type(
          optimization_guide::proto::MEMORY_BANK_TYPE_TEXT_SELECTION);
      break;
    case MemoryBankType::kImage:
      mb_proto.set_type(optimization_guide::proto::MEMORY_BANK_TYPE_IMAGE);
      break;
  }
  mb_proto.set_timestamp_ms(entry.timestamp.InMillisecondsSinceUnixEpoch());
  mb_proto.set_url(entry.url.spec());
  mb_proto.set_tab_title(entry.tab_title);
  if (entry.selected_text.has_value()) {
    mb_proto.set_selected_text(*entry.selected_text);
  }
  for (const auto& tag : entry.tags) {
    mb_proto.add_tags(tag);
  }
  return mb_proto;
}

// Returns true if `entry` is an image with an HTTP or HTTPS URL. Note that
// WebUI's `cr-auto-img` (`chrome://image/`) does not support HTTP and only
// renders HTTPS image URLs.
bool HasHttpImageUrl(const MemoryBankEntry& entry) {
  return entry.type == MemoryBankType::kImage && entry.image_url.has_value() &&
         entry.image_url->SchemeIsHTTPOrHTTPS();
}

// Downscales `bitmap` to fit within `max_dimension` x `max_dimension` pixels
// (when `max_dimension` > 0 and either dimension exceeds it), preserving its
// aspect ratio, and PNG-encodes it. Since PNG is lossless, a photo can be
// many times larger re-encoded as PNG than the source image.
FetchedChatImage EncodeChatImageToPng(std::vector<size_t> entry_indices,
                                      int max_dimension,
                                      const SkBitmap& bitmap) {
  SkBitmap scaled_bitmap = bitmap;
  const int longest_side = std::max(bitmap.width(), bitmap.height());
  if (max_dimension > 0 && longest_side > max_dimension) {
    gfx::Size scaled_size = gfx::ScaleToRoundedSize(
        gfx::Size(bitmap.width(), bitmap.height()),
        static_cast<float>(max_dimension) / longest_side);
    // Ensure neither dimension rounds down to 0 for extreme aspect ratios.
    scaled_size.SetToMax(gfx::Size(1, 1));
    scaled_bitmap = skia::ImageOperations::Resize(
        bitmap, skia::ImageOperations::RESIZE_BEST, scaled_size.width(),
        scaled_size.height());
  }
  return FetchedChatImage{
      .entry_indices = std::move(entry_indices),
      .png_bytes = gfx::PNGCodec::EncodeBGRASkBitmap(
          scaled_bitmap, /*discard_transparency=*/false),
  };
}

void OnChatImageFetched(
    std::vector<size_t> entry_indices,
    base::OnceCallback<void(FetchedChatImage)> barrier_callback,
    const gfx::Image& image,
    const image_fetcher::RequestMetadata& /*metadata*/) {
  if (image.IsEmpty()) {
    std::move(barrier_callback)
        .Run(FetchedChatImage{.entry_indices = std::move(entry_indices)});
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
      base::BindOnce(&EncodeChatImageToPng, std::move(entry_indices),
                     features::kMaxMemoryBankChatImageDimension.Get(),
                     image.AsBitmap()),
      std::move(barrier_callback));
}

base::TimeDelta GetDurationOfCurrentOrLastVisit(
    content::WebContents* web_contents) {
  if (tabs::TabInterface* tab =
          tabs::TabInterface::MaybeGetFromContents(web_contents)) {
    if (contextual_tasks::ContextualTasksTabVisitTracker* tracker =
            contextual_tasks::ContextualTasksTabVisitTracker::From(tab)) {
      return tracker->GetDurationOfCurrentOrLastVisit();
    }
  }
  return base::TimeDelta();
}

using TabContextBarrierCallback = base::RepeatingCallback<void(
    std::pair<TabData, std::optional<optimization_guide::proto::PageContext>>)>;

void OnPageContentExtracted(
    TabContextBarrierCallback barrier_callback,
    base::WeakPtr<content::WebContents> web_contents,
    base::WeakPtr<content::Page> page,
    std::optional<page_content_annotations::ExtractedPageContentResult>
        extracted_result) {
  // Protect against navigations during the async extraction.
  if (!web_contents || !page || !page->IsPrimary()) {
    barrier_callback.Run(std::make_pair(TabData(), std::nullopt));
    return;
  }

  // Populate the tab data to be used in the barrier callback.
  TabData tab;
  SessionID session_id =
      sessions::SessionTabHelper::IdForTab(web_contents.get());
  tab.id = session_id.is_valid() ? session_id.id() : -1;
  tab.title = base::UTF16ToUTF8(web_contents->GetTitle());
  tab.url = web_contents->GetLastCommittedURL();
  tab.last_active_time = web_contents->GetLastActiveTime();
  tab.last_foreground_duration =
      GetDurationOfCurrentOrLastVisit(web_contents.get());

  std::optional<optimization_guide::proto::PageContext> page_context;
  if (extracted_result && extracted_result->page_content) {
    page_context.emplace();
    *page_context->mutable_annotated_page_content() =
        extracted_result->page_content->data;
  }
  barrier_callback.Run(std::make_pair(std::move(tab), std::move(page_context)));
}

ThirdPartyData::GroupType ToThirdPartyGroupType(
    optimization_guide::proto::BrowserBasedTodosResponse::GroupType
        group_type) {
  switch (group_type) {
    case optimization_guide::proto::BrowserBasedTodosResponse::
        GROUP_TYPE_READING_LIST:
      return ThirdPartyData::GroupType::kReadingList;
    case optimization_guide::proto::BrowserBasedTodosResponse::
        GROUP_TYPE_NUDGE_TO_CLOSE:
      return ThirdPartyData::GroupType::kNudgeToClose;
    case optimization_guide::proto::BrowserBasedTodosResponse::
        GROUP_TYPE_UNFINISHED:
      return ThirdPartyData::GroupType::kUnfinishedAction;
    case optimization_guide::proto::BrowserBasedTodosResponse::
        GROUP_TYPE_SHOPPING_CART:
      return ThirdPartyData::GroupType::kShoppingCart;
    case optimization_guide::proto::BrowserBasedTodosResponse::
        GROUP_TYPE_UNSPECIFIED:
    default:
      return ThirdPartyData::GroupType::kNoMatch;
  }
}

std::optional<personal_context::proto::Timestamp> TimeToProtoTimestamp(
    base::Time time) {
  if (time < base::Time::UnixEpoch() || time.is_inf()) {
    return std::nullopt;
  }
  const base::TimeDelta since_epoch = time - base::Time::UnixEpoch();
  personal_context::proto::Timestamp timestamp;
  timestamp.set_seconds(since_epoch.InSeconds());
  timestamp.set_nanos(
      static_cast<int32_t>((since_epoch % base::Seconds(1)).InNanoseconds()));
  return timestamp;
}

base::Time ProtoTimestampToTime(
    const personal_context::proto::Timestamp& timestamp) {
  return base::Time::FromSecondsSinceUnixEpoch(timestamp.seconds()) +
         base::Nanoseconds(timestamp.nanos());
}

personal_context::proto::AutoTodoItem ToAutoTodoItemProto(
    const AutoTodoEntry& entry) {
  personal_context::proto::AutoTodoItem proto;
  proto.set_id(entry.id);
  proto.set_title(entry.title);
  proto.set_description(entry.description);
  proto.set_importance_score(entry.importance_score);
  switch (entry.status) {
    case AutoTodoEntry::Status::kActive:
      proto.set_status(personal_context::proto::AutoTodoItem::STATUS_ACTIVE);
      break;
    case AutoTodoEntry::Status::kCompleted:
      proto.set_status(personal_context::proto::AutoTodoItem::STATUS_COMPLETED);
      break;
    case AutoTodoEntry::Status::kDismissed:
      proto.set_status(personal_context::proto::AutoTodoItem::STATUS_DISMISSED);
      break;
  }
  if (const FirstPartyData* first_party =
          std::get_if<FirstPartyData>(&entry.data)) {
    if (first_party->actionable_url.has_value() &&
        !first_party->actionable_url->is_empty()) {
      proto.set_actionable_url(first_party->actionable_url->spec());
    }
    for (const SourceReference& ref : first_party->source_references) {
      personal_context::proto::SourceReference* source_ref =
          proto.add_source_references();
      std::visit(
          absl::Overload{
              [source_ref](const GmailReference& gmail) {
                personal_context::proto::GmailReference* gmail_ref =
                    source_ref->mutable_gmail();
                gmail_ref->set_message_url(gmail.url.spec());
                gmail_ref->set_subject(gmail.subject);
              },
              [source_ref](const ChromeHistoryEntry& history_entry) {
                personal_context::proto::ChromeHistoryEntry* history_proto =
                    source_ref->mutable_chrome_history_entry();
                history_proto->set_url(history_entry.url.spec());
                history_proto->set_title(history_entry.title);
                if (std::optional<personal_context::proto::Timestamp>
                        visit_timestamp = TimeToProtoTimestamp(
                            history_entry.visit_timestamp)) {
                  *history_proto->mutable_visit_timestamp() =
                      *std::move(visit_timestamp);
                }
              },
              [source_ref](const SearchQuery& search_query) {
                personal_context::proto::SearchQuery* search_proto =
                    source_ref->mutable_search_query();
                search_proto->set_query(search_query.query);
                if (std::optional<personal_context::proto::Timestamp>
                        timestamp =
                            TimeToProtoTimestamp(search_query.timestamp)) {
                  *search_proto->mutable_timestamp() = *std::move(timestamp);
                }
              },
          },
          ref);
    }
  }
  return proto;
}

const net::BackoffEntry::Policy* GetFirstPartyAutoTodosBackoffPolicy() {
  static net::BackoffEntry::Policy policy;
  policy = {
      .num_errors_to_ignore = 0,
      .initial_delay_ms =
          features::kFirstPartyAutoTodosRetryDelay.Get().InMilliseconds(),
      .multiply_factor = 2.0,
      .jitter_factor = 0.0,
      .maximum_backoff_ms = base::Minutes(10).InMilliseconds(),
      .entry_lifetime_ms = -1,
      .always_use_initial_delay = false,
  };
  return &policy;
}

void AppendTrimmedPart(std::vector<std::string_view>& parts,
                       std::string_view text) {
  std::string_view trimmed = base::TrimWhitespaceASCII(text, base::TRIM_ALL);
  if (!trimmed.empty()) {
    parts.push_back(trimmed);
  }
}

// Returns the passage to embed for an image `entry`, combining an optional
// on-device visual `caption` with its host page title and any user-provided
// annotations (note, collection, and tags).
std::vector<std::string> GetPassagesForImageMemoryBankEntry(
    const MemoryBankEntry& entry,
    std::string_view caption = {}) {
  std::vector<std::string_view> parts;
  AppendTrimmedPart(parts, caption);
  AppendTrimmedPart(parts, entry.tab_title);
  if (entry.note) {
    AppendTrimmedPart(parts, *entry.note);
  }
  if (entry.collection) {
    AppendTrimmedPart(parts, *entry.collection);
  }
  for (const std::string& tag : entry.tags) {
    AppendTrimmedPart(parts, tag);
  }
  if (parts.empty()) {
    return {};
  }
  return {base::JoinString(parts, " ")};
}

// Returns the passages to embed for `entry`, mirroring the candidates that
// `page_content_annotations::GenerateEmbeddingsCandidates()` creates for pages:
// the text split into passages, followed by the title and the title with the
// URL. Tab entries hold the extracted page content. Text selections are split
// the same way so long selections fit the model input, but without a minimum
// passage length so short selections are kept. Image entries are embedded as a
// single passage combining their page title and user annotations.
std::vector<std::string> GetPassagesForMemoryBankEntry(
    const MemoryBankEntry& entry) {
  switch (entry.type) {
    case MemoryBankType::kTab:
    case MemoryBankType::kTextSelection: {
      std::vector<std::string> passages;
      if (entry.selected_text && !entry.selected_text->empty()) {
        passages = page_content_annotations::CreatePassagesFromText(
            *entry.selected_text,
            passage_embeddings::kMaxWordsPerAggregatePassage.Get(),
            entry.type == MemoryBankType::kTab
                ? passage_embeddings::kMinWordsPerPassage.Get()
                : 0,
            passage_embeddings::kMaxPassagesPerPage.Get());
      }
      if (!entry.tab_title.empty()) {
        passages.push_back(entry.tab_title);
        if (entry.url.is_valid()) {
          passages.push_back(
              base::StrCat({entry.tab_title, " - ", entry.url.spec()}));
        }
      }
      return passages;
    }
    case MemoryBankType::kImage:
      return GetPassagesForImageMemoryBankEntry(entry);
  }
  return {};
}

}  // namespace

ContextHubService::ContextHubService(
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
    std::unique_ptr<optimization_guide::ModelBrokerClient> model_broker_client,
    std::unique_ptr<ProjectResumeStore> project_resume_store)
    : profile_(CHECK_DEREF(profile)),
      identity_manager_(CHECK_DEREF(identity_manager)),
      personal_context_service_(CHECK_DEREF(personal_context_service)),
      optimization_guide_remote_model_executor_(
          CHECK_DEREF(optimization_guide_remote_model_executor)),
      tab_group_sync_service_(CHECK_DEREF(tab_group_sync_service)),
      page_content_extraction_service_(
          CHECK_DEREF(page_content_extraction_service)),
      embedder_(embedder),
      tab_group_chat_history_cache_(
          features::kMaxTabGroupChatHistoryTurns.Get()),
      memory_bank_chat_history_cache_(
          features::kMaxMemoryBankChatHistoryTurns.Get()),
      todo_feedback_cache_(features::kMaxTodoFeedbackCacheSize.Get()),
      context_hub_backend_(std::move(context_hub_backend)),
      memory_bank_(std::move(memory_bank)),
      model_broker_client_(std::move(model_broker_client)),
      tab_group_store_(std::move(tab_group_store)),
      auto_todos_store_(std::move(auto_todos_store)),
      project_resume_fetcher_(project_resume_store
                                  ? std::make_unique<ProjectResumeFetcher>(
                                        &personal_context_service_.get(),
                                        std::move(project_resume_store))
                                  : nullptr) {
  CHECK(memory_bank_);
  memory_bank_observation_.Observe(memory_bank_.get());
  identity_manager_observation_.Observe(&identity_manager_.get());
  // Ratings are only collected during the fishfood experiment. Once the param
  // is turned off (e.g. via Finch at teardown), wipe anything left behind.
  if (!features::kTopicsFishfoodFeedback.Get()) {
    profile_->GetPrefs()->ClearPref(prefs::kContextHubTopicsFishfoodFeedback);
  }
  // Auto Tab Groups preferences are only kept while the feature is enabled;
  // wipe anything left behind once it is turned off (e.g. at experiment
  // teardown).
  if (!base::FeatureList::IsEnabled(
          browser::context_hub::mojom::kAutoTabGroups)) {
    profile_->GetPrefs()->ClearPref(prefs::kContextHubAutoTabGroupsPreferences);
  }
  if (scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory =
          profile_->GetURLLoaderFactory()) {
    image_fetcher_ = std::make_unique<image_fetcher::ImageFetcherImpl>(
        std::make_unique<ImageDecoderImpl>(), std::move(url_loader_factory));
  }
  if (auto_todos_store_) {
    auto_todos_store_->AddObserver(this);
    // Observe system suspend and resume events so that sleep duration can be
    // accounted for, since monotonic timers freeze during suspend.
    base::PowerMonitor::GetInstance()->AddPowerSuspendObserver(this);
    first_party_auto_todos_timer_.Start(
        FROM_HERE, features::kFirstPartyAutoTodosInterval.Get(),
        base::BindRepeating(
            &ContextHubService::OnFirstPartyAutoTodosTimerTriggered,
            weak_factory_.GetWeakPtr()));
    MaybeTriggerFirstPartyAutoTodosGeneration();

#if !BUILDFLAG(IS_ANDROID)
    browser_tab_strip_tracker_ =
        std::make_unique<BrowserTabStripTracker>(this, this);
    browser_tab_strip_tracker_->Init();
#endif
  }
  if (embedder_ && context_hub_backend_ && embedder_metadata_provider) {
    // Embeddings are only stored in the database backend. Observe last since
    // the provider may notify synchronously, which starts the embeddings
    // backfill.
    embedder_metadata_observation_.Observe(embedder_metadata_provider);
  }
}

ContextHubService::~ContextHubService() {
  if (auto_todos_store_) {
    base::PowerMonitor::GetInstance()->RemovePowerSuspendObserver(this);
    auto_todos_store_->RemoveObserver(this);
  }
  if (pending_tab_todos_callback_) {
    observers_.Notify(&Observer::OnThirdPartyAutoTodosGenerationStateChanged,
                      false);
    std::move(pending_tab_todos_callback_).Run(false);
  }
  if (is_generating_first_party_auto_todos_) {
    observers_.Notify(&Observer::OnFirstPartyAutoTodosGenerationStateChanged,
                      false);
    for (auto& cb : std::exchange(pending_first_party_callbacks_, {})) {
      if (cb) {
        std::move(cb).Run(false);
      }
    }
  }
  // Answers the callers that are still waiting for Project Resume cards.
  project_resume_fetcher_.reset();
}

#if !BUILDFLAG(IS_ANDROID)
bool ContextHubService::ShouldTrackBrowser(BrowserWindowInterface* browser) {
  return browser->GetProfile() == &profile_.get();
}

void ContextHubService::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  // Delete any cached AutoTodos that are associated with a removed tab.
  if (change.type() == TabStripModelChange::kRemoved) {
    const TabStripModelChange::Remove* remove = change.GetRemove();
    for (const auto& removed_tab : remove->contents) {
      if (TabRemoveReasonUtils::WillDeleteWebContents(
              removed_tab.remove_reason)) {
        content::WebContents* contents =
            removed_tab.contents
                ? removed_tab.contents.get()
                : (removed_tab.tab ? removed_tab.tab->GetContents() : nullptr);
        if (contents) {
          SessionID session_id = sessions::SessionTabHelper::IdForTab(contents);
          if (session_id.is_valid()) {
            DeleteAutoTodoByTabId(session_id.id(), base::DoNothing());
          }
        }
      }
    }
  }
}
#endif

void ContextHubService::MaybeTriggerFirstPartyAutoTodosGeneration() {
  if (!identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSignin) ||
      !identity_manager_->AreRefreshTokensLoaded()) {
    return;
  }
  const base::TimeDelta time_since_last_generation =
      base::Time::Now() - first_party_generation_metadata_.last_generation_time;
  if (!first_party_generation_metadata_.last_generation_time.is_null() &&
      time_since_last_generation >= base::TimeDelta() &&
      time_since_last_generation <
          features::kFirstPartyAutoTodosInterval.Get()) {
    return;
  }
  GenerateFirstPartyAutoTodos(base::DoNothing());
}

void ContextHubService::OnFirstPartyAutoTodosTimerTriggered() {
  if (auto_todos_store_) {
    auto_todos_store_->DeleteExpiredEntries(base::DoNothing());
  }
  MaybeTriggerFirstPartyAutoTodosGeneration();
}

GURL ContextHubService::BuildGoogleSearchUrl(std::string_view query) const {
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(&profile_.get());
  if (!template_url_service) {
    return GURL();
  }
  const TemplateURL* default_provider =
      template_url_service->GetDefaultSearchProvider();
  const SearchTermsData& search_terms_data =
      template_url_service->search_terms_data();
  // Search History queries come from Google Search, so only re-link them when
  // Google is the default search provider; sending them to another engine
  // would not reproduce the user's search.
  if (!default_provider ||
      default_provider->GetEngineType(search_terms_data) !=
          SEARCH_ENGINE_GOOGLE ||
      !default_provider->url_ref().SupportsReplacement(search_terms_data)) {
    return GURL();
  }
  return default_provider->GenerateSearchURL(search_terms_data,
                                             base::UTF8ToUTF16(query));
}

void ContextHubService::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  const signin::PrimaryAccountChangeEvent::Type event_type =
      event_details.GetEventTypeFor(signin::ConsentLevel::kSignin);
  if (event_type == signin::PrimaryAccountChangeEvent::Type::kNone) {
    return;
  }
  // `kSet` also covers a direct switch from one primary account to another, so
  // any change ends the previous account's Project Resume state.
  if (project_resume_fetcher_) {
    project_resume_fetcher_->Reset();
  }
  if (event_type == signin::PrimaryAccountChangeEvent::Type::kSet) {
    // Trigger generation when a primary account signs in to ensure 1P
    // AutoTodos are fetched as soon as the user is authenticated.
    MaybeTriggerFirstPartyAutoTodosGeneration();
  }
}

void ContextHubService::OnRefreshTokensLoaded() {
  // Trigger generation once refresh tokens finish loading after startup to
  // ensure authenticated network requests can succeed.
  MaybeTriggerFirstPartyAutoTodosGeneration();
}

void ContextHubService::OnErrorStateOfRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info,
    const GoogleServiceAuthError& error,
    signin_metrics::SourceForRefreshTokenOperation token_operation_source) {
  // Trigger generation if an authentication error has been resolved for the
  // primary account (e.g. after the user re-authenticates).
  if (account_info.account_id == identity_manager_->GetPrimaryAccountId(
                                     signin::ConsentLevel::kSignin) &&
      error.state() == GoogleServiceAuthError::NONE) {
    MaybeTriggerFirstPartyAutoTodosGeneration();
  }
}

void ContextHubService::OnResume() {
  if (!auto_todos_store_) {
    return;
  }
  // RepeatingTimer uses TimeTicks (monotonic clock), which freezes across
  // system suspend on most platforms. Use Time::Now() (wall-clock time) to
  // determine the actual elapsed time since the last generation.
  const base::TimeDelta time_since_last_generation =
      base::Time::Now() - first_party_generation_metadata_.last_generation_time;
  if (first_party_generation_metadata_.last_generation_time.is_null() ||
      time_since_last_generation < base::TimeDelta() ||
      time_since_last_generation >=
          features::kFirstPartyAutoTodosInterval.Get()) {
    // 24+ hours have passed while suspended (or never generated). Clean up
    // expired entries and trigger generation now.
    auto_todos_store_->DeleteExpiredEntries(base::DoNothing());
    MaybeTriggerFirstPartyAutoTodosGeneration();
  } else {
    // Less than 24 hours have passed. Adjust the timer delay so that time spent
    // asleep counts toward the 24-hour interval instead of freezing it.
    const base::TimeDelta remaining =
        features::kFirstPartyAutoTodosInterval.Get() -
        time_since_last_generation;
    first_party_auto_todos_timer_.Start(
        FROM_HERE, remaining,
        base::BindRepeating(
            &ContextHubService::OnFirstPartyAutoTodosTimerTriggered,
            weak_factory_.GetWeakPtr()));
  }
}

void ContextHubService::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void ContextHubService::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void ContextHubService::OnAutoTodosChanged(
    base::span<const AutoTodoEntry> entries) {
  observers_.Notify(&Observer::OnAutoTodosChanged, entries);
}

void ContextHubService::OnMemoryBankEntryAdded(const MemoryBankEntry& entry) {
  ComputeMemoryBankEmbeddings(entry);
  observers_.Notify(&Observer::OnMemoryBankEntryAdded, entry);
}

void ContextHubService::OnMemoryBankEntryUpdated(
    int64_t id,
    const std::vector<std::string>& tags,
    const std::optional<std::string>& note,
    const std::optional<std::string>& collection) {
  if (CanComputeMemoryBankEmbeddings()) {
    // TODO(crbug.com/570703760): Have `UpdateMemoryBankEntryAnnotations()` pass
    // the updated `MemoryBankEntry` to `OnMemoryBankEntryUpdated()` so
    // recomputing embeddings does not require re-fetching the entry.
    memory_bank_pending_annotation_update_ids_[id]++;
    context_hub_backend_->GetMemoryBankEntriesByIds(
        base::span_from_ref(id),
        base::BindOnce(
            &ContextHubService::OnMemoryBankEntriesFetchedForAnnotationUpdate,
            weak_factory_.GetWeakPtr(), id));
  }
  observers_.Notify(&Observer::OnMemoryBankEntryUpdated, id, tags, note,
                    collection);
}

void ContextHubService::OnMemoryBankEntriesDeleted(
    const std::vector<int64_t>& ids) {
  observers_.Notify(&Observer::OnMemoryBankEntriesDeleted, ids);
}

void ContextHubService::EmbedderMetadataUpdated(
    passage_embeddings::EmbedderMetadata metadata) {
  if (embedder_metadata_ &&
      embedder_metadata_->model_version == metadata.model_version) {
    return;
  }
  embedder_metadata_ = metadata;
  // Embeddings computed by a different model are not comparable, so drop any
  // in-flight jobs from a previous model version and let the backend wipe
  // stored embeddings before recomputing them below.
  memory_bank_pending_annotation_update_ids_.clear();
  memory_bank_image_caption_jobs_.clear();
  memory_bank_embedding_jobs_.clear();
  memory_bank_query_embedding_job_.reset();
  context_hub_backend_->SetMemoryBankEmbeddingsVersion(
      embedder_metadata_->model_version,
      base::BindOnce(&ContextHubService::OnMemoryBankEmbeddingsVersionSet,
                     weak_factory_.GetWeakPtr()));
}

void ContextHubService::OnMemoryBankEmbeddingsVersionSet(bool success) {
  if (!success) {
    // Stored embeddings may still come from a previous model, so stop computing
    // new ones rather than mixing models. A later metadata update retries.
    embedder_metadata_.reset();
    memory_bank_pending_annotation_update_ids_.clear();
    memory_bank_image_caption_jobs_.clear();
    memory_bank_embedding_jobs_.clear();
    memory_bank_query_embedding_job_.reset();
    return;
  }
  context_hub_backend_->GetMemoryBankEntryIdsWithoutEmbeddings(base::BindOnce(
      &ContextHubService::OnMemoryBankEntryIdsWithoutEmbeddingsFetched,
      weak_factory_.GetWeakPtr()));
}

void ContextHubService::OnMemoryBankEntryIdsWithoutEmbeddingsFetched(
    std::vector<int64_t> ids) {
  if (ids.empty()) {
    return;
  }
  context_hub_backend_->GetMemoryBankEntriesByIds(
      ids, base::BindOnce(
               &ContextHubService::OnMemoryBankEntriesFetchedForEmbeddings,
               weak_factory_.GetWeakPtr()));
}

void ContextHubService::OnMemoryBankEntriesFetchedForEmbeddings(
    std::vector<MemoryBankEntry> entries) {
  for (const MemoryBankEntry& entry : entries) {
    ComputeMemoryBankEmbeddings(entry);
  }
}

void ContextHubService::OnMemoryBankEntriesFetchedForAnnotationUpdate(
    int64_t id,
    std::vector<MemoryBankEntry> entries) {
  auto it = memory_bank_pending_annotation_update_ids_.find(id);
  if (it == memory_bank_pending_annotation_update_ids_.end()) {
    return;
  }
  if (--it->second == 0) {
    memory_bank_pending_annotation_update_ids_.erase(it);
    if (!entries.empty() && entries[0].type == MemoryBankType::kImage) {
      ComputeMemoryBankEmbeddings(entries[0]);
    }
  }
}

bool ContextHubService::CanComputeMemoryBankEmbeddings() {
  return embedder_ && context_hub_backend_ && embedder_metadata_.has_value();
}

void ContextHubService::ComputeMemoryBankEmbeddings(
    const MemoryBankEntry& entry) {
  if (!CanComputeMemoryBankEmbeddings()) {
    return;
  }
  if (entry.type == MemoryBankType::kImage &&
      MaybeEnqueueImageCaptionJob(entry)) {
    return;
  }
  StartMemoryBankEmbeddingJob(entry.id, GetPassagesForMemoryBankEntry(entry));
}

bool ContextHubService::MaybeEnqueueImageCaptionJob(
    const MemoryBankEntry& entry) {
  if (!base::FeatureList::IsEnabled(features::kMemoryBankImageCaptions) ||
      !HasHttpImageUrl(entry) || !image_fetcher_ || !model_broker_client_) {
    if (memory_bank_image_caption_jobs_.erase(entry.id) > 0) {
      MaybeStartNextImageCaptionJob();
    }
    return false;
  }
  // Cancel any in-flight embedding job for this entry while its visual
  // caption is being generated.
  memory_bank_embedding_jobs_.erase(entry.id);
  // TODO(crbug.com/570703760): Use a dedicated traffic annotation for caption
  // image fetches. `kMemoryBankImageFetchTrafficAnnotation` only describes
  // Memory Bank Chat fetches.
  memory_bank_image_caption_jobs_.insert_or_assign(
      entry.id, std::make_unique<ImageCaptionJob>(
                    entry, image_fetcher_.get(), model_broker_client_.get(),
                    kMemoryBankImageFetchTrafficAnnotation,
                    base::BindOnce(&ContextHubService::OnImageCaptionGenerated,
                                   weak_factory_.GetWeakPtr())));
  MaybeStartNextImageCaptionJob();
  return true;
}

void ContextHubService::MaybeStartNextImageCaptionJob() {
  for (const auto& [id, job] : memory_bank_image_caption_jobs_) {
    if (job->is_running()) {
      return;
    }
  }
  if (!memory_bank_image_caption_jobs_.empty()) {
    memory_bank_image_caption_jobs_.begin()->second->Start();
  }
}

void ContextHubService::OnImageCaptionGenerated(MemoryBankEntry entry,
                                                std::string caption) {
  const int64_t entry_id = entry.id;
  memory_bank_image_caption_jobs_.erase(entry_id);
  MaybeStartNextImageCaptionJob();
  if (memory_bank_pending_annotation_update_ids_.contains(entry_id)) {
    return;
  }
  StartMemoryBankEmbeddingJob(
      entry_id, GetPassagesForImageMemoryBankEntry(entry, caption));
}

void ContextHubService::StartMemoryBankEmbeddingJob(
    int64_t entry_id,
    std::vector<std::string> passages) {
  CHECK(CanComputeMemoryBankEmbeddings());
  if (passages.empty()) {
    // TODO(crbug.com/570703760): Clear stored embeddings for the entry in
    // `ContextHubBackend` once per-entry embedding deletion is supported.
    memory_bank_embedding_jobs_.erase(entry_id);
    return;
  }
  // Saved entries are not time critical, so yield to user-initiated work such
  // as search queries.
  memory_bank_embedding_jobs_.insert_or_assign(
      entry_id,
      embedder_->ComputePassagesEmbeddings(
          passage_embeddings::PassagePriority::kPassive, std::move(passages),
          base::BindOnce(&ContextHubService::OnMemoryBankEmbeddingsComputed,
                         weak_factory_.GetWeakPtr(), entry_id)));
}

void ContextHubService::OnMemoryBankEmbeddingsComputed(
    int64_t entry_id,
    std::vector<std::string> passages,
    std::vector<passage_embeddings::Embedding> embeddings,
    uint64_t job_id,
    passage_embeddings::ComputeEmbeddingsStatus status) {
  // Ignore jobs that were superseded by a newer job for the same entry, dropped
  // because the entry was deleted, or computed by a previous model version
  // (`EmbedderMetadataUpdated()` clears all in-flight jobs). The latter keeps
  // stale embeddings from being stored after the embeddings version changes.
  auto it = memory_bank_embedding_jobs_.find(entry_id);
  if (it == memory_bank_embedding_jobs_.end() || it->second.id() != job_id) {
    return;
  }
  memory_bank_embedding_jobs_.erase(it);
  if (status != passage_embeddings::ComputeEmbeddingsStatus::kSuccess) {
    return;
  }
  context_hub_backend_->AddOrUpdateMemoryBankEmbeddings(
      entry_id, std::move(embeddings), base::DoNothing());
}

void ContextHubService::GenerateFirstPartyAutoTodos(
    AutoTodosStore::OperationCallback callback) {
  if (!auto_todos_store_) {
    if (callback) {
      std::move(callback).Run(false);
    }
    return;
  }

  if (callback) {
    pending_first_party_callbacks_.push_back(std::move(callback));
  }

  // If a request is already in flight, simply attach the callback and wait for
  // completion instead of rejecting the call or sending duplicate requests.
  if (is_generating_first_party_auto_todos_) {
    return;
  }

  first_party_generation_metadata_.has_error = false;
  is_generating_first_party_auto_todos_ = true;
  observers_.Notify(&Observer::OnFirstPartyAutoTodosGenerationStateChanged,
                    true);

  // Fetch all existing items from the store to use as deduplication input to
  // the server.
  auto_todos_store_->GetAllItems(
      base::BindOnce(&ContextHubService::OnCachedFirstPartyAutoTodosFetched,
                     weak_factory_.GetWeakPtr()));
}

void ContextHubService::OnCachedFirstPartyAutoTodosFetched(
    std::vector<AutoTodoEntry> stored_todos) {
  if (!auto_todos_store_ || !is_generating_first_party_auto_todos_) {
    FinishFirstPartyAutoTodosGeneration(/*success=*/false);
    return;
  }

  personal_context::proto::AutoTodosRequest request_metadata;
  for (const AutoTodoEntry& entry : stored_todos) {
    if (entry.is_first_party()) {
      *request_metadata.add_existing_todos() = ToAutoTodoItemProto(entry);
    }
  }

  ExecuteFirstPartyAutoTodosFetch(std::move(request_metadata),
                                  std::make_unique<net::BackoffEntry>(
                                      GetFirstPartyAutoTodosBackoffPolicy()));
}

void ContextHubService::ExecuteFirstPartyAutoTodosFetch(
    personal_context::proto::AutoTodosRequest request_metadata,
    std::unique_ptr<net::BackoffEntry> backoff) {
  if (!auto_todos_store_ || !is_generating_first_party_auto_todos_) {
    FinishFirstPartyAutoTodosGeneration(/*success=*/false);
    return;
  }

  personal_context::ContextMemoryRequestOptions options;
  options.request_timeout = features::kAutoTodosTimeoutSeconds.Get();

  personal_context_service_->FetchContext(
      personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
      request_metadata, options,
      base::BindOnce(&ContextHubService::OnFirstPartyAutoTodosFetched,
                     weak_factory_.GetWeakPtr(), request_metadata,
                     std::move(backoff)));
}

bool ContextHubService::IsGeneratingFirstPartyAutoTodos() const {
  return is_generating_first_party_auto_todos_;
}

AutoTodosGenerationMetadata ContextHubService::GetFirstPartyGenerationMetadata()
    const {
  return first_party_generation_metadata_;
}

AutoTodosGenerationMetadata ContextHubService::GetThirdPartyGenerationMetadata()
    const {
  return third_party_generation_metadata_;
}

void ContextHubService::GenerateTabBasedTodos(
    std::vector<base::WeakPtr<content::WebContents>> tabs,
    AutoTodosStore::OperationCallback callback) {
  if (!auto_todos_store_ || pending_tab_todos_callback_) {
    if (callback) {
      std::move(callback).Run(false);
    }
    return;
  }

  third_party_generation_metadata_.has_error = false;

  auto_todos_store_->GetAllItems(base::BindOnce(
      &ContextHubService::OnAllAutoTodosFetchedForTabBasedTodos,
      weak_factory_.GetWeakPtr(), std::move(tabs), std::move(callback)));
}

void ContextHubService::OnAllAutoTodosFetchedForTabBasedTodos(
    std::vector<base::WeakPtr<content::WebContents>> tabs,
    AutoTodosStore::OperationCallback callback,
    std::vector<AutoTodoEntry> stored_todos) {
  if (!auto_todos_store_ || pending_tab_todos_callback_) {
    if (callback) {
      std::move(callback).Run(false);
    }
    return;
  }

  base::flat_set<int64_t> cached_tab_ids;
  for (const auto& entry : stored_todos) {
    if (entry.is_third_party()) {
      if (auto tab_id = entry.tab_id()) {
        cached_tab_ids.insert(*tab_id);
      }
    }
  }

  std::vector<base::WeakPtr<content::WebContents>> eligible_tabs;
  for (auto& tab : tabs) {
    if (!tab) {
      continue;
    }
    // Only consider tabs that are not actively visible.
    if (tab->GetVisibility() == content::Visibility::VISIBLE) {
      continue;
    }
    // Only consider unpinned tabs.
    if (tabs::TabInterface* tab_interface =
            tabs::TabInterface::MaybeGetFromContents(tab.get())) {
      if (tab_interface->IsPinned()) {
        continue;
      }
    }
    // Only consider tabs that have a valid last active time.
    // All tabs are sent to the model and filtered out by varying time
    // thresholds based on group type. This will be simplified in the future to
    // a lightweight pre-classifier.
    if (tab->GetLastActiveTime() <= base::Time::UnixEpoch()) {
      continue;
    }
    SessionID session_id = sessions::SessionTabHelper::IdForTab(tab.get());
    int64_t tab_id = session_id.is_valid() ? session_id.id() : -1;
    if (tab_id != -1 && cached_tab_ids.contains(tab_id)) {
      continue;
    }
    eligible_tabs.push_back(std::move(tab));
  }

  if (eligible_tabs.empty()) {
    third_party_generation_metadata_.last_generation_time = base::Time::Now();
    third_party_generation_metadata_.has_error = false;
    if (callback) {
      // Return early if there are no eligible tabs to process. Return true to
      // indicate that the operation was successful, just with no results.
      std::move(callback).Run(true);
    }
    return;
  }

  // Store the callback to be invoked when page context extraction and model
  // execution are complete.
  pending_tab_todos_callback_ = std::move(callback);
  observers_.Notify(&Observer::OnThirdPartyAutoTodosGenerationStateChanged,
                    true);

  // Collects the asynchronous page content extraction results across all
  // eligible tabs. Once all tab extractions have completed, `barrier_callback`
  // aggregates the results and invokes `OnTabContextsFetched`.
  TabContextBarrierCallback barrier_callback = base::BarrierCallback<std::pair<
      TabData, std::optional<optimization_guide::proto::PageContext>>>(
      eligible_tabs.size(),
      base::BindOnce(&ContextHubService::OnTabContextsFetched,
                     weak_factory_.GetWeakPtr()));

  for (auto& tab : eligible_tabs) {
    // See if the tab needs to be loaded to get its WebContents to extract the
    // page content from.
    tab->GetController().LoadIfNecessary();

    // Get the page content from the primary page.
    content::Page& primary_page = tab->GetPrimaryPage();
    base::WeakPtr<content::Page> page_weak_ptr = primary_page.GetWeakPtr();
    page_content_extraction_service_
        ->GetExtractedPageContentAndEligibilityForPageAsync(
            primary_page,
            base::BindOnce(&OnPageContentExtracted, barrier_callback,
                           std::move(tab), std::move(page_weak_ptr)),
            /*trigger_if_not_cached=*/true);
  }
}

void ContextHubService::OnTabContextsFetched(
    std::vector<
        std::pair<TabData,
                  std::optional<optimization_guide::proto::PageContext>>>
        tab_contexts) {
  if (!pending_tab_todos_callback_) {
    return;
  }

  // Add all eligible tabs to the pending MES requests queue.
  for (auto& [tab, page_context] : tab_contexts) {
    if (tab.id != -1 && tab.url.is_valid() &&
        tab.last_active_time > base::Time::UnixEpoch() && page_context) {
      pending_tab_todos_requests_.emplace(std::move(tab),
                                          std::move(*page_context));
    }
  }

  // Start processing the MES requests.
  ProcessNextTabBasedTodosMesBatch();
}

void ContextHubService::ProcessNextTabBasedTodosMesBatch() {
  // If all pending requests have been dispatched and no active model executions
  // remain, commit all generated todos to the store in a single batch.
  if (pending_tab_todos_requests_.empty() && active_tab_todos_requests_ == 0) {
    if (!generated_tab_todos_.empty()) {
      auto_todos_store_->AddAllTodos(
          generated_tab_todos_,
          base::BindOnce(&ContextHubService::FinishTabBasedTodosGeneration,
                         weak_factory_.GetWeakPtr()));
    } else {
      FinishTabBasedTodosGeneration(/*success=*/true);
    }
    return;
  }

  // Dispatch requests up to the maximum concurrency limit.
  while (active_tab_todos_requests_ < kMaxConcurrentMesRequests &&
         !pending_tab_todos_requests_.empty()) {
    auto [tab, page_context] = std::move(pending_tab_todos_requests_.front());
    pending_tab_todos_requests_.pop();
    active_tab_todos_requests_++;

    // Construct the ContextHubRequest proto with the tab and its page context.
    optimization_guide::proto::ContextHubRequest request;
    request.set_request_type(optimization_guide::proto::
                                 CONTEXT_HUB_REQUEST_TYPE_BROWSER_BASED_TODOS);
    optimization_guide::proto::EntryItem* entry_item =
        request.add_entry_items();
    optimization_guide::proto::Tab* tab_proto = entry_item->mutable_tab();
    tab_proto->set_tab_id(tab.id);
    tab_proto->set_title(tab.title);
    tab_proto->set_url(tab.url.spec());
    tab_proto->set_last_active_timestamp_ms(
        tab.last_active_time.InMillisecondsSinceUnixEpoch());
    if (tab.last_foreground_duration.is_positive()) {
      tab_proto->set_last_foreground_duration_ms(
          tab.last_foreground_duration.InMilliseconds());
    }
    *tab_proto->mutable_page_context() = std::move(page_context);

    int64_t tab_id = tab.id;
    base::Time last_active_time = tab.last_active_time;

    optimization_guide_remote_model_executor_->ExecuteModel(
        optimization_guide::ModelBasedCapabilityKey::kContextHub, request,
        optimization_guide::ModelExecutionOptions(),
        base::BindOnce(&ContextHubService::OnTabBasedTodosMesResponseReceived,
                       weak_factory_.GetWeakPtr(), tab_id, last_active_time));
  }
}

void ContextHubService::OnTabBasedTodosMesResponseReceived(
    int64_t tab_id,
    base::Time last_active_time,
    optimization_guide::OptimizationGuideModelExecutionResult result,
    std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry) {
  // Decrement active request count to free up a concurrency slot.
  active_tab_todos_requests_--;

  // Parse the model execution response and extract any generated todo.
  if (result.response.has_value()) {
    std::optional<optimization_guide::proto::ContextHubResponse> response =
        optimization_guide::ParsedAnyMetadata<
            optimization_guide::proto::ContextHubResponse>(*result.response);
    if (response && response->has_browser_based_todos_response()) {
      const auto& todo_proto = response->browser_based_todos_response();
      ThirdPartyData::GroupType group_type =
          ToThirdPartyGroupType(todo_proto.group_type());
      // Only record the todo if a valid non-empty title was generated and the
      // group type matches a known actionable category.
      if (!todo_proto.todo_title().empty() &&
          group_type != ThirdPartyData::GroupType::kNoMatch) {
        AutoTodoEntry entry;
        entry.title = todo_proto.todo_title();
        entry.description = todo_proto.todo_description();
        entry.status = AutoTodoEntry::Status::kActive;

        ThirdPartyData third_party;
        third_party.tab_id = tab_id;
        third_party.last_active_timestamp = last_active_time;
        third_party.group_type = group_type;
        entry.data = std::move(third_party);

        generated_tab_todos_.push_back(std::move(entry));
      }
    }
  }

  // Continue processing remaining queued requests or finalize generation.
  ProcessNextTabBasedTodosMesBatch();
}

void ContextHubService::FinishTabBasedTodosGeneration(bool success) {
  active_tab_todos_requests_ = 0;
  pending_tab_todos_requests_ = {};
  generated_tab_todos_.clear();
  third_party_generation_metadata_.has_error = !success;

  if (success) {
    third_party_generation_metadata_.last_generation_time = base::Time::Now();
  }

  observers_.Notify(&Observer::OnThirdPartyAutoTodosGenerationStateChanged,
                    false);

  if (pending_tab_todos_callback_) {
    std::move(pending_tab_todos_callback_).Run(success);
  }
}

void ContextHubService::OnFirstPartyAutoTodosFetched(
    personal_context::proto::AutoTodosRequest request_metadata,
    std::unique_ptr<net::BackoffEntry> backoff,
    personal_context::FetchContextResult result) {
  if (!result.response.has_value()) {
    const bool is_transient =
        result.response.error().error() !=
            personal_context::ContextMemoryError::ExecutionError::kUnknown &&
        result.response.error().transient();
    if (is_transient && backoff &&
        backoff->failure_count() <
            features::kFirstPartyAutoTodosMaxRetries.Get()) {
      // Retry the request after exponential backoff if the error is transient
      // and retries are remaining.
      backoff->InformOfRequest(/*succeeded=*/false);
      const base::TimeDelta retry_delay = backoff->GetTimeUntilRelease();
      first_party_auto_todos_retry_timer_.Start(
          FROM_HERE, retry_delay,
          base::BindOnce(&ContextHubService::ExecuteFirstPartyAutoTodosFetch,
                         weak_factory_.GetWeakPtr(),
                         std::move(request_metadata), std::move(backoff)));
      return;
    }
    FinishFirstPartyAutoTodosGeneration(/*success=*/false);
    return;
  }

  personal_context::proto::AutoTodosResponse response;
  if (!response.ParseFromString(result.response.value().value())) {
    FinishFirstPartyAutoTodosGeneration(/*success=*/false);
    return;
  }

  std::vector<AutoTodoEntry> entries;
  entries.reserve(response.todos_size());
  for (const personal_context::proto::AutoTodoItem& todo : response.todos()) {
    AutoTodoEntry entry;
    if (!todo.id().empty()) {
      entry.id = todo.id();
    }
    entry.title = todo.title();
    entry.description = todo.description();
    entry.importance_score = todo.importance_score();
    entry.status = AutoTodoEntry::Status::kActive;

    FirstPartyData first_party;
    if (!todo.actionable_url().empty()) {
      first_party.actionable_url = GURL(todo.actionable_url());
    }
    for (const personal_context::proto::SourceReference& ref :
         todo.source_references()) {
      if (ref.has_gmail()) {
        first_party.source_references.push_back(
            GmailReference{.url = GURL(ref.gmail().message_url()),
                           .subject = std::string(ref.gmail().subject())});
      } else if (ref.has_chrome_history_entry()) {
        const personal_context::proto::ChromeHistoryEntry& history_proto =
            ref.chrome_history_entry();
        ChromeHistoryEntry history_entry{
            .url = GURL(history_proto.url()),
            .title = std::string(history_proto.title()),
        };
        if (history_proto.has_visit_timestamp()) {
          history_entry.visit_timestamp =
              ProtoTimestampToTime(history_proto.visit_timestamp());
        }
        first_party.source_references.push_back(std::move(history_entry));
      } else if (ref.has_search_query()) {
        const personal_context::proto::SearchQuery& search_proto =
            ref.search_query();
        // A blank query gives the UI nothing to show or open, so drop the
        // reference rather than surfacing an empty search link.
        std::string_view query =
            base::TrimWhitespaceASCII(search_proto.query(), base::TRIM_ALL);
        if (query.empty()) {
          continue;
        }
        // The search URL is built browser-side from the default search
        // provider; references are only surfaced when Google is the default
        // search provider.
        GURL search_url = BuildGoogleSearchUrl(query);
        if (!search_url.is_valid()) {
          continue;
        }
        SearchQuery search_query{
            .query = std::string(query),
            .search_url = std::move(search_url),
        };
        if (search_proto.has_timestamp()) {
          search_query.timestamp =
              ProtoTimestampToTime(search_proto.timestamp());
        }
        first_party.source_references.push_back(std::move(search_query));
      }
    }
    entry.data = std::move(first_party);
    entries.push_back(std::move(entry));
  }

  auto_todos_store_->AddAllTodos(
      std::move(entries),
      base::BindOnce(&ContextHubService::FinishFirstPartyAutoTodosGeneration,
                     weak_factory_.GetWeakPtr()));
}

void ContextHubService::FinishFirstPartyAutoTodosGeneration(bool success) {
  is_generating_first_party_auto_todos_ = false;
  first_party_auto_todos_retry_timer_.Stop();
  first_party_generation_metadata_.has_error = !success;
  if (success) {
    first_party_generation_metadata_.last_generation_time = base::Time::Now();
    // Reset the periodic background timer so the 24-hour countdown restarts
    // from this generation (whether triggered automatically or manually). This
    // prevents a manual generation (e.g. 2 hours before the scheduled timer)
    // from causing the upcoming timer tick to see recent todos and skip,
    // which would leave them unrefreshed for up to 48 hours.
    // Use Start() rather than Reset() to ensure the delay is explicitly
    // restored to the full 24-hour interval even if it was previously shortened
    // by OnResume().
    first_party_auto_todos_timer_.Start(
        FROM_HERE, features::kFirstPartyAutoTodosInterval.Get(),
        base::BindRepeating(
            &ContextHubService::OnFirstPartyAutoTodosTimerTriggered,
            weak_factory_.GetWeakPtr()));
  }
  observers_.Notify(&Observer::OnFirstPartyAutoTodosGenerationStateChanged,
                    false);
  for (auto& cb : std::exchange(pending_first_party_callbacks_, {})) {
    if (cb) {
      std::move(cb).Run(success);
    }
  }
}

void ContextHubService::GetAutoTodos(GetAutoTodosCallback callback) const {
  if (!auto_todos_store_) {
    std::move(callback).Run({});
    return;
  }
  auto_todos_store_->GetAllItems(std::move(callback));
}

void ContextHubService::UpdateAutoTodo(
    AutoTodoEntry item,
    AutoTodosStore::OperationCallback callback) {
  if (!auto_todos_store_) {
    std::move(callback).Run(false);
    return;
  }
  auto_todos_store_->AddOrUpdateItem(std::move(item), std::move(callback));
}

void ContextHubService::DeleteAutoTodoByTabId(
    int64_t tab_id,
    AutoTodosStore::OperationCallback callback) {
  if (!auto_todos_store_) {
    std::move(callback).Run(false);
    return;
  }
  auto_todos_store_->DeleteItemByTabId(tab_id, std::move(callback));
}

void ContextHubService::ClearFirstPartyAutoTodos(
    AutoTodosStore::OperationCallback callback) {
  if (!auto_todos_store_) {
    std::move(callback).Run(false);
    return;
  }
  first_party_generation_metadata_ = {};
  auto_todos_store_->ClearFirstPartyTodos(std::move(callback));
}

void ContextHubService::ClearThirdPartyAutoTodos(
    AutoTodosStore::OperationCallback callback) {
  if (!auto_todos_store_) {
    std::move(callback).Run(false);
    return;
  }
  third_party_generation_metadata_ = {};
  auto_todos_store_->ClearThirdPartyTodos(std::move(callback));
}

void ContextHubService::SetTodoFeedback(
    browser::context_hub::mojom::AutoTodoItemFeedbackPtr feedback) {
  if (!feedback) {
    return;
  }
  todo_feedback_cache_.Put(feedback->todo_id, feedback->liked);
}

void ContextHubService::DeleteTodoFeedback(const std::string& id) {
  auto it = todo_feedback_cache_.Peek(id);
  if (it != todo_feedback_cache_.end()) {
    todo_feedback_cache_.Erase(it);
  }
}

void ContextHubService::ClearTodoFeedbacks() {
  todo_feedback_cache_.Clear();
}

std::vector<browser::context_hub::mojom::AutoTodoItemFeedbackPtr>
ContextHubService::GetTodoFeedbacks() const {
  std::vector<browser::context_hub::mojom::AutoTodoItemFeedbackPtr> feedbacks;
  feedbacks.reserve(todo_feedback_cache_.size());
  for (const auto& [todo_id, liked] : todo_feedback_cache_) {
    auto feedback = browser::context_hub::mojom::AutoTodoItemFeedback::New();
    feedback->todo_id = todo_id;
    feedback->liked = liked;
    feedbacks.push_back(std::move(feedback));
  }
  return feedbacks;
}

void ContextHubService::SetTopicFeedback(
    browser::context_hub::mojom::TopicFeedbackPtr feedback) {
  if (!feedback || !feedback->snapshot || feedback->id.empty()) {
    return;
  }
  // The rating time is a browser-side fact; never trust the WebUI's value.
  feedback->snapshot->time_rated = base::Time::Now();
  // TODO(crbug.com/568422896): Cap the number of stored entries (e.g. via a
  // FeatureParam), evicting the oldest by `time_rated`, and record UMA for
  // the stored count and eviction frequency.
  ScopedDictPrefUpdate update(profile_->GetPrefs(),
                              prefs::kContextHubTopicsFishfoodFeedback);
  update->Set(feedback->id, TopicFeedbackToDict(*feedback));
}

void ContextHubService::DeleteTopicFeedback(const std::string& topic_id) {
  PrefService* pref_service = profile_->GetPrefs();
  // Avoid scheduling a pref write when there is nothing to remove.
  if (!pref_service->GetDict(prefs::kContextHubTopicsFishfoodFeedback)
           .contains(topic_id)) {
    return;
  }
  ScopedDictPrefUpdate update(pref_service,
                              prefs::kContextHubTopicsFishfoodFeedback);
  update->Remove(topic_id);
}

void ContextHubService::ClearTopicFeedbacks() {
  profile_->GetPrefs()->ClearPref(prefs::kContextHubTopicsFishfoodFeedback);
}

std::vector<browser::context_hub::mojom::TopicFeedbackPtr>
ContextHubService::GetTopicFeedbacks() const {
  std::vector<browser::context_hub::mojom::TopicFeedbackPtr> feedbacks;
  const base::DictValue& dict =
      profile_->GetPrefs()->GetDict(prefs::kContextHubTopicsFishfoodFeedback);
  feedbacks.reserve(dict.size());
  for (const auto [topic_id, value] : dict) {
    const base::DictValue* feedback_dict = value.GetIfDict();
    if (!feedback_dict) {
      continue;
    }
    if (auto feedback = TopicFeedbackFromDict(topic_id, *feedback_dict)) {
      feedbacks.push_back(std::move(feedback));
    }
  }
  return feedbacks;
}

void ContextHubService::AddTabGroupChatHistoryTurn(
    optimization_guide::proto::ChatHistoryTurn::Role role,
    std::string_view message_content) {
  optimization_guide::proto::ChatHistoryTurn turn;
  turn.set_role(role);
  turn.set_message_content(message_content);
  turn.set_timestamp_ms(base::Time::Now().InMillisecondsSinceUnixEpoch());
  TabGroupChatHistoryTurnId id =
      tab_group_chat_history_turn_id_generator_.GenerateNextId();
  tab_group_chat_history_cache_.Put(id, std::move(turn));
}

std::vector<optimization_guide::proto::ChatHistoryTurn>
ContextHubService::GetTabGroupChatHistory() const {
  std::vector<optimization_guide::proto::ChatHistoryTurn> history;
  history.reserve(tab_group_chat_history_cache_.size());
  for (const auto& [id, turn] :
       std::views::reverse(tab_group_chat_history_cache_)) {
    history.push_back(turn);
  }
  return history;
}

void ContextHubService::ClearTabGroupChatHistory() {
  tab_group_chat_history_cache_.Clear();
}

std::string ContextHubService::GetEffectiveAutoTabGroupsPreferences() const {
  const std::string& stored = profile_->GetPrefs()->GetString(
      prefs::kContextHubAutoTabGroupsPreferences);
  return stored.empty() ? kDefaultAutoTabGroupsPreferences : stored;
}

bool ContextHubService::SetAutoTabGroupsPreferences(std::string_view text) {
  if (!StoreAutoTabGroupsPreferences(
          text, browser::context_hub::mojom::PreferencesChangeSource::kUser)) {
    return false;
  }
  ++auto_tab_groups_preferences_generation_;
  return true;
}

bool ContextHubService::StoreAutoTabGroupsPreferences(
    std::string_view text,
    browser::context_hub::mojom::PreferencesChangeSource source) {
  if (!base::FeatureList::IsEnabled(
          browser::context_hub::mojom::kAutoTabGroups)) {
    return false;
  }
  std::string_view trimmed = base::TrimWhitespaceASCII(text, base::TRIM_ALL);
  if (trimmed.size() > kMaxAutoTabGroupsPreferencesLength) {
    return false;
  }
  PrefService* pref_service = profile_->GetPrefs();
  if (trimmed.empty()) {
    pref_service->ClearPref(prefs::kContextHubAutoTabGroupsPreferences);
  } else {
    pref_service->SetString(prefs::kContextHubAutoTabGroupsPreferences,
                            trimmed);
  }
  observers_.Notify(&Observer::OnAutoTabGroupsPreferencesChanged,
                    GetEffectiveAutoTabGroupsPreferences(), source);
  return true;
}

void ContextHubService::AddMemoryBankChatHistoryTurn(
    optimization_guide::proto::ChatHistoryTurn::Role role,
    std::string_view message_content,
    std::vector<MemoryBankChatCitation> citations) {
  MemoryBankChatHistoryTurn entry;
  entry.turn.set_role(role);
  entry.turn.set_message_content(message_content);
  entry.turn.set_timestamp_ms(base::Time::Now().InMillisecondsSinceUnixEpoch());
  entry.citations = std::move(citations);
  MemoryBankChatHistoryTurnId id =
      memory_bank_chat_history_turn_id_generator_.GenerateNextId();
  memory_bank_chat_history_cache_.Put(id, std::move(entry));
}

std::vector<MemoryBankChatHistoryTurn>
ContextHubService::GetMemoryBankChatHistory() const {
  std::vector<MemoryBankChatHistoryTurn> history;
  history.reserve(memory_bank_chat_history_cache_.size());
  for (const auto& [id, history_turn] :
       std::views::reverse(memory_bank_chat_history_cache_)) {
    history.push_back(history_turn);
  }
  return history;
}

void ContextHubService::ClearMemoryBankChatHistory() {
  memory_bank_chat_history_cache_.Clear();
}

void ContextHubService::SetPendingMemoryBankEntry(
    MemoryBankEntry entry,
    base::WeakPtr<content::WebContents> web_contents) {
  pending_memory_bank_entry_ = std::move(entry);
  pending_memory_bank_web_contents_ = std::move(web_contents);
}

std::optional<MemoryBankEntry> ContextHubService::GetPendingMemoryBankEntry()
    const {
  return pending_memory_bank_entry_;
}

bool ContextHubService::SavePendingMemoryBankEntry(
    std::vector<std::string> tags,
    std::optional<std::string> note,
    std::optional<std::string> collection) {
  if (!pending_memory_bank_entry_.has_value()) {
    return false;
  }
  MemoryBankEntry entry = std::move(*pending_memory_bank_entry_);
  pending_memory_bank_entry_.reset();
  base::WeakPtr<content::WebContents> web_contents =
      std::move(pending_memory_bank_web_contents_);
  pending_memory_bank_web_contents_.reset();

  entry.tags = std::move(tags);
  entry.note = std::move(note);
  entry.collection = std::move(collection);
  SaveMemoryBankEntry(std::move(entry), base::DoNothing(),
                      std::move(web_contents));
  return true;
}

void ContextHubService::SaveMemoryBankEntry(
    MemoryBankEntry entry,
    MemoryBank::OperationCompleteCallback callback,
    base::WeakPtr<content::WebContents> web_contents) {
  if (entry.type == MemoryBankType::kTab) {
    content::WebContents* target_web_contents =
        (web_contents && !web_contents->IsBeingDestroyed() &&
         web_contents->GetLastCommittedURL() == entry.url)
            ? web_contents.get()
            : nullptr;
    if (target_web_contents) {
      content::Page& primary_page = target_web_contents->GetPrimaryPage();
      base::WeakPtr<content::Page> page_weak_ptr = primary_page.GetWeakPtr();

      page_content_extraction_service_
          ->GetExtractedPageContentAndEligibilityForPageAsync(
              primary_page,
              base::BindOnce(&ContextHubService::
                                 OnPageContentExtractedForSaveMemoryBankEntry,
                             weak_factory_.GetWeakPtr(), std::move(entry),
                             std::move(page_weak_ptr), std::move(callback)),
              /*trigger_if_not_cached=*/true);
      return;
    }

    // If no matching WebContents was found, ignore any caller-provided text and
    // save the tab entry with null selected_text.
    entry.selected_text = std::nullopt;
  }

  memory_bank_->SaveMemoryBankEntry(std::move(entry), std::move(callback));
}

void ContextHubService::OnPageContentExtractedForSaveMemoryBankEntry(
    MemoryBankEntry entry,
    base::WeakPtr<content::Page> page,
    MemoryBank::OperationCompleteCallback callback,
    std::optional<page_content_annotations::ExtractedPageContentResult>
        result) {
  entry.selected_text = std::nullopt;
  // Check the extraction result first so that a null result (e.g. when the
  // WebContents is torn down mid-extraction) never touches `page`.
  if (result && result->page_content && page && page->IsPrimary() &&
      page->GetMainDocument().GetLastCommittedURL() == entry.url) {
    std::vector<std::string> text_pieces;
    page_content_annotations::CollectTextForContentNodesRecursively(
        result->page_content->data.root_node(), text_pieces);
    if (!text_pieces.empty()) {
      entry.selected_text = base::JoinString(text_pieces, " ");
    }
  }

  // TODO(crbug.com/562124587): Consider not saving tab entries without
  // extracted page content once the Save to Memory Bank UI can surface save
  // failures.
  memory_bank_->SaveMemoryBankEntry(std::move(entry), std::move(callback));
}

void ContextHubService::UpdateMemoryBankEntryAnnotations(
    int64_t id,
    std::vector<std::string> tags,
    std::optional<std::string> note,
    std::optional<std::string> collection,
    MemoryBank::OperationCompleteCallback callback) {
  memory_bank_->UpdateEntryAnnotations(id, std::move(tags), std::move(note),
                                       std::move(collection),
                                       std::move(callback));
}

void ContextHubService::DeleteEntries(
    base::span<const int64_t> ids,
    MemoryBank::OperationCompleteCallback callback) {
  // Drop in-flight captioning and embedding jobs first so a late result cannot
  // store embeddings for an entry that no longer exists.
  for (int64_t id : ids) {
    memory_bank_pending_annotation_update_ids_.erase(id);
    memory_bank_image_caption_jobs_.erase(id);
    memory_bank_embedding_jobs_.erase(id);
  }
  MaybeStartNextImageCaptionJob();
  memory_bank_->DeleteEntries(ids, std::move(callback));
}

void ContextHubService::GetAllEntries(
    MemoryBank::GetEntriesCallback callback) const {
  memory_bank_->GetAllEntries(std::move(callback));
}

void ContextHubService::GetEntriesByIds(
    base::span<const int64_t> ids,
    MemoryBank::GetEntriesCallback callback) const {
  memory_bank_->GetEntriesByIds(ids, std::move(callback));
}

void ContextHubService::GetAllMemoryBankTags(
    MemoryBank::GetStringsCallback callback) const {
  memory_bank_->GetAllTags(std::move(callback));
}

void ContextHubService::GetAllMemoryBankCollections(
    MemoryBank::GetStringsCallback callback) const {
  memory_bank_->GetAllCollections(std::move(callback));
}

void ContextHubService::SearchMemoryBankEntries(
    std::string query,
    MemoryBank::GetEntriesCallback callback) {
  // Drop any in-flight query job first so a newer search (including a blank
  // one) always supersedes the previous query and causes its callback to
  // receive no results in `OnMemoryBankQueryEmbeddingComputed()`.
  memory_bank_query_embedding_job_.reset();
  if (!CanComputeMemoryBankEmbeddings() ||
      base::TrimWhitespaceASCII(query, base::TRIM_ALL).empty()) {
    std::move(callback).Run({});
    return;
  }
  memory_bank_query_embedding_job_ = embedder_->ComputePassagesEmbeddings(
      passage_embeddings::PassagePriority::kUserInitiated, {std::move(query)},
      base::BindOnce(&ContextHubService::OnMemoryBankQueryEmbeddingComputed,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

void ContextHubService::OnMemoryBankQueryEmbeddingComputed(
    MemoryBank::GetEntriesCallback callback,
    std::vector<std::string> query_passages,
    std::vector<passage_embeddings::Embedding> query_embeddings,
    uint64_t job_id,
    passage_embeddings::ComputeEmbeddingsStatus status) {
  // Ignore queries that were superseded by a newer query or computed by a
  // previous model version (`EmbedderMetadataUpdated()` drops the job), since
  // their embeddings would not be comparable with the stored ones.
  if (!memory_bank_query_embedding_job_ ||
      memory_bank_query_embedding_job_->id() != job_id) {
    std::move(callback).Run({});
    return;
  }
  memory_bank_query_embedding_job_.reset();
  if (status != passage_embeddings::ComputeEmbeddingsStatus::kSuccess ||
      query_embeddings.size() != 1u) {
    std::move(callback).Run({});
    return;
  }
  context_hub_backend_->SearchMemoryBankEntriesByEmbedding(
      std::move(query_embeddings.front()),
      features::kMemoryBankSearchScoreThreshold.Get(),
      features::kMaxMemoryBankSearchResults.Get(), std::move(callback));
}

void ContextHubService::GetTabGroups(GetTabGroupsCallback callback) const {
  if (tab_group_store_) {
    tab_group_store_->GetAllGroups(std::move(callback));
  } else {
    std::move(callback).Run({});
  }
}

void ContextHubService::DeleteAllTabGroups(base::OnceClosure callback) {
  if (tab_group_store_) {
    tab_group_store_->DeleteAllGroups(std::move(callback));
  } else {
    std::move(callback).Run();
  }
}

void ContextHubService::ReplaceTabGroups(std::vector<TabGroupEntry> groups,
                                         base::OnceClosure callback) {
  if (!tab_group_store_) {
    std::move(callback).Run();
    return;
  }
  tab_group_store_->DeleteAllGroups(base::BindOnce(
      [](base::WeakPtr<ContextHubService> self,
         std::vector<TabGroupEntry> groups, base::OnceClosure callback) {
        if (!self || !self->tab_group_store_) {
          std::move(callback).Run();
          return;
        }
        self->tab_group_store_->AddAllGroups(std::move(groups),
                                             std::move(callback));
      },
      weak_factory_.GetWeakPtr(), std::move(groups), std::move(callback)));
}

void ContextHubService::ConfirmAllTabGroups(
    ConfirmAllTabGroupsCallback callback) {
  if (!tab_group_store_) {
    std::move(callback).Run(false, {});
    return;
  }
  tab_group_store_->GetAllGroups(
      base::BindOnce(&ContextHubService::OnAllTabGroupsFetchedForConfirmation,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

std::optional<base::Uuid> ContextHubService::AddTabGroupToSyncService(
    const TabGroupEntry& entry) {
  auto saved_group = ToSavedTabGroup(entry);
  if (!saved_group) {
    return std::nullopt;
  }
  base::Uuid guid = saved_group->saved_guid();
  tab_group_sync_service_->AddGroup(*std::move(saved_group));
  return guid;
}

std::vector<base::Uuid> ContextHubService::AddTabGroupsToSyncService(
    base::span<const TabGroupEntry> entries) {
  std::vector<base::Uuid> added_group_guids;
  for (const TabGroupEntry& entry : entries) {
    if (auto guid = AddTabGroupToSyncService(entry)) {
      added_group_guids.push_back(*guid);
    }
  }
  return added_group_guids;
}

void ContextHubService::OnAllTabGroupsFetchedForConfirmation(
    ConfirmAllTabGroupsCallback callback,
    std::vector<TabGroupEntry> groups) {
  std::vector<base::Uuid> added_group_guids = AddTabGroupsToSyncService(groups);
  const bool groups_created = !added_group_guids.empty();
  FinishTabGroupSession(
      groups_created,
      base::BindOnce(std::move(callback), true, std::move(added_group_guids)));
}

void ContextHubService::FinishTabGroupSession(bool groups_created,
                                              base::OnceClosure done) {
  std::vector<optimization_guide::proto::ChatHistoryTurn> history =
      GetTabGroupChatHistory();
  if (groups_created &&
      std::ranges::any_of(
          history, [](const optimization_guide::proto::ChatHistoryTurn& turn) {
            return turn.role() ==
                   optimization_guide::proto::ChatHistoryTurn::ROLE_USER;
          })) {
    RefineAutoTabGroupsPreferences(std::move(history));
  }
  ClearTabGroupChatHistory();
  DeleteAllTabGroups(std::move(done));
}

void ContextHubService::RefineAutoTabGroupsPreferences(
    std::vector<optimization_guide::proto::ChatHistoryTurn> history) {
  if (auto_tab_groups_preference_refinement_in_flight_) {
    return;
  }
  optimization_guide::proto::ContextHubRequest request;
  request.set_request_type(
      optimization_guide::proto::
          CONTEXT_HUB_REQUEST_TYPE_AUTO_TAB_GROUPS_PREFERENCE_REFINEMENT);
  for (optimization_guide::proto::ChatHistoryTurn& turn : history) {
    *request.add_chat_history() = std::move(turn);
  }
  request.set_auto_tab_groups_preferences(
      GetEffectiveAutoTabGroupsPreferences());

  auto_tab_groups_preference_refinement_in_flight_ = true;
  optimization_guide_remote_model_executor_->ExecuteModel(
      optimization_guide::ModelBasedCapabilityKey::kContextHub, request,
      optimization_guide::ModelExecutionOptions(),
      base::BindOnce(
          &ContextHubService::HandleAutoTabGroupsPreferenceRefinementResult,
          weak_factory_.GetWeakPtr(), auto_tab_groups_preferences_generation_));
}

void ContextHubService::HandleAutoTabGroupsPreferenceRefinementResult(
    uint64_t generation,
    optimization_guide::OptimizationGuideModelExecutionResult result,
    std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry) {
  auto_tab_groups_preference_refinement_in_flight_ = false;
  if (!result.response.has_value()) {
    return;
  }
  std::optional<optimization_guide::proto::ContextHubResponse> response =
      optimization_guide::ParsedAnyMetadata<
          optimization_guide::proto::ContextHubResponse>(*result.response);
  if (!response ||
      !response->has_auto_tab_groups_preference_refinement_response()) {
    return;
  }
  std::string_view refined = base::TrimWhitespaceASCII(
      response->auto_tab_groups_preference_refinement_response().preferences(),
      base::TRIM_ALL);
  // Ignore empty responses so `StoreAutoTabGroupsPreferences()` does not reset
  // to defaults.
  if (refined.empty()) {
    return;
  }
  // Drop stale results if the user saved or reset while the request was in
  // flight.
  if (generation != auto_tab_groups_preferences_generation_) {
    return;
  }
  if (refined == GetEffectiveAutoTabGroupsPreferences()) {
    return;
  }
  StoreAutoTabGroupsPreferences(
      refined,
      browser::context_hub::mojom::PreferencesChangeSource::kRefinement);
}

std::vector<TabGroupEntry> ContextHubService::GetConfirmedTabGroups() const {
  std::vector<tab_groups::SavedTabGroup> groups =
      tab_group_sync_service_->GetAllGroups();
  // Filter out closed or remotely synced tab groups that do not have active
  // tabs open in any browser window.
  std::erase_if(groups, [](const tab_groups::SavedTabGroup& group) {
    return !group.local_group_id().has_value() ||
           !std::ranges::any_of(group.saved_tabs(), [](const auto& tab) {
             return tab.local_tab_id().has_value();
           });
  });
  return FromSavedTabGroups(groups);
}

std::optional<TabGroupEntry> ContextHubService::GetConfirmedTabGroup(
    const base::Uuid& group_guid) const {
  std::optional<tab_groups::SavedTabGroup> group =
      tab_group_sync_service_->GetGroup(group_guid);
  if (!group.has_value()) {
    return std::nullopt;
  }
  return FromSavedTabGroup(*group);
}

std::optional<tab_groups::LocalTabGroupID>
ContextHubService::GetLocalGroupIdForConfirmedGroup(
    const base::Uuid& group_guid) const {
  std::optional<tab_groups::SavedTabGroup> group =
      tab_group_sync_service_->GetGroup(group_guid);
  return group.has_value() ? group->local_group_id() : std::nullopt;
}

bool ContextHubService::RemoveConfirmedTabGroup(const base::Uuid& group_guid) {
  std::optional<tab_groups::SavedTabGroup> group =
      tab_group_sync_service_->GetGroup(group_guid);
  if (!group.has_value()) {
    return false;
  }
  tab_group_sync_service_->RemoveGroup(group_guid);
  return true;
}

bool ContextHubService::RemoveAllConfirmedTabGroups() {
  std::vector<tab_groups::SavedTabGroup> all_groups =
      tab_group_sync_service_->GetAllGroups();
  for (const tab_groups::SavedTabGroup& group : all_groups) {
    tab_group_sync_service_->RemoveGroup(group.saved_guid());
  }
  return true;
}

void ContextHubService::ConnectLocalTabGroup(
    const base::Uuid& group_guid,
    const tab_groups::LocalTabGroupID& local_id) {
  tab_group_sync_service_->ConnectLocalTabGroup(
      group_guid, local_id, tab_groups::OpeningSource::kOpenedFromRevisitUi);
}

// TODO(crbug.com/531938478): Update to handle APC ingestion.
void ContextHubService::GenerateTabGroups(std::vector<TabData> tabs,
                                          const std::string& user_command,
                                          GroupTabsCallback callback) {
  optimization_guide::proto::ContextHubRequest request;
  request.set_request_type(
      optimization_guide::proto::CONTEXT_HUB_REQUEST_TYPE_GROUPING);

  std::vector<TabGroupEntry> confirmed_groups = GetConfirmedTabGroups();
  base::flat_set<int64_t> existing_ids =
      base::MakeFlatSet<int64_t>(tabs, {}, &TabData::id);

  for (const TabGroupEntry& confirmed_group : confirmed_groups) {
    optimization_guide::proto::TabGroupMinimal* group_proto =
        request.add_pre_existing_tab_groups();
    group_proto->set_label(confirmed_group.label);
    group_proto->set_group_id(confirmed_group.id);
    for (const TabData& tab : confirmed_group.tabs) {
      if (tab.id != SessionID::InvalidValue().id()) {
        group_proto->add_tab_ids(tab.id);
        if (!existing_ids.contains(tab.id)) {
          existing_ids.insert(tab.id);
          tabs.push_back(tab);
        }
      }
    }
  }

  if (tabs.size() < 2) {
    std::move(callback).Run({}, std::move(tabs), /*text_response=*/"");
    return;
  }

  for (const TabData& tab : tabs) {
    optimization_guide::proto::EntryItem* entry_item =
        request.add_entry_items();
    optimization_guide::proto::Tab* tab_proto = entry_item->mutable_tab();
    tab_proto->set_tab_id(tab.id);
    tab_proto->set_title(tab.title);
    tab_proto->set_url(tab.url.spec());
  }

  for (const auto& turn : GetTabGroupChatHistory()) {
    *request.add_chat_history() = turn;
  }

  std::string_view trimmed_command =
      base::TrimWhitespaceASCII(user_command, base::TRIM_ALL);
  if (!trimmed_command.empty()) {
    request.set_user_command(std::string(trimmed_command));
    AddTabGroupChatHistoryTurn(
        optimization_guide::proto::ChatHistoryTurn::ROLE_USER, trimmed_command);
  }

  // Send user/LLM generated grouping preferences.
  if (const std::string& stored = profile_->GetPrefs()->GetString(
          prefs::kContextHubAutoTabGroupsPreferences);
      !stored.empty()) {
    request.set_auto_tab_groups_preferences(stored);
  }

  optimization_guide_remote_model_executor_->ExecuteModel(
      optimization_guide::ModelBasedCapabilityKey::kContextHub, request,
      optimization_guide::ModelExecutionOptions(),
      base::BindOnce(&ContextHubService::HandleTabGroupModelExecutionResult,
                     weak_factory_.GetWeakPtr(), std::move(tabs),
                     std::move(callback)));
}

void ContextHubService::ExecuteMemoryBankChat(
    base::span<const int64_t> entry_ids,
    const std::string& user_command,
    bool save_to_history,
    MemoryBankChatCallback callback) {
  std::string_view trimmed_command =
      base::TrimWhitespaceASCII(user_command, base::TRIM_ALL);
  if (trimmed_command.empty()) {
    std::move(callback).Run(std::nullopt, {});
    return;
  }

  GetEntriesByIds(
      entry_ids,
      base::BindOnce(&ContextHubService::OnMemoryBankEntriesFetched,
                     weak_factory_.GetWeakPtr(), std::string(trimmed_command),
                     save_to_history, std::move(callback)));
}

void ContextHubService::OnMemoryBankEntriesFetched(
    const std::string& user_command,
    bool save_to_history,
    MemoryBankChatCallback callback,
    std::vector<MemoryBankEntry> entries) {
  optimization_guide::proto::ContextHubRequest request;
  request.set_request_type(
      optimization_guide::proto::CONTEXT_HUB_REQUEST_TYPE_MEMORY_BANK_CHAT);

  // Only the first `max_image_count` image entries get their images fetched
  // and attached; the rest are sent with metadata only. Entries rather than
  // distinct image URLs are counted, since every attached entry adds its own
  // copy of the image bytes to `request`.
  const size_t max_image_count = features::kMaxMemoryBankChatImages.Get();
  size_t image_count = 0;
  base::flat_map<GURL, std::vector<size_t>> image_entry_indices_by_url;
  for (size_t i = 0; i < entries.size(); ++i) {
    *request.add_entry_items()->mutable_memory_bank_entry() =
        ToMemoryBankEntryProto(entries[i]);
    if (HasHttpImageUrl(entries[i]) && image_count < max_image_count) {
      image_entry_indices_by_url[*entries[i].image_url].push_back(i);
      ++image_count;
    }
  }

  if (save_to_history) {
    for (const auto& [id, history_turn] :
         std::views::reverse(memory_bank_chat_history_cache_)) {
      *request.add_chat_history() = history_turn.turn;
    }
  }

  request.set_user_command(user_command);

  if (!image_fetcher_ || image_entry_indices_by_url.empty()) {
    DispatchMemoryBankChatRequest(std::move(entries), request, save_to_history,
                                  std::move(callback));
    return;
  }

  auto barrier_callback = base::BarrierCallback<FetchedChatImage>(
      image_entry_indices_by_url.size(),
      base::BindOnce(&ContextHubService::OnMemoryBankChatImagesFetched,
                     weak_factory_.GetWeakPtr(), std::move(entries),
                     std::move(request), save_to_history, std::move(callback)));

  for (auto& [image_url, entry_indices] : image_entry_indices_by_url) {
    image_fetcher::ImageFetcherParams params(
        kMemoryBankImageFetchTrafficAnnotation, "ContextHubMemoryBank");
    params.set_max_download_size(
        network::SimpleURLLoader::kMaxBoundedStringDownloadSize);
    image_fetcher_->FetchImage(
        image_url,
        base::BindOnce(&OnChatImageFetched, std::move(entry_indices),
                       barrier_callback),
        std::move(params));
  }
}

void ContextHubService::OnMemoryBankChatImagesFetched(
    std::vector<MemoryBankEntry> entries,
    optimization_guide::proto::ContextHubRequest request,
    bool save_to_history,
    MemoryBankChatCallback callback,
    const std::vector<FetchedChatImage>& fetched_images) {
  for (const FetchedChatImage& fetched_image : fetched_images) {
    if (!fetched_image.png_bytes.has_value() ||
        fetched_image.png_bytes->empty()) {
      continue;
    }
    for (size_t entry_index : fetched_image.entry_indices) {
      if (base::checked_cast<int>(entry_index) < request.entry_items_size()) {
        request.mutable_entry_items(base::checked_cast<int>(entry_index))
            ->mutable_memory_bank_entry()
            ->set_image_bytes(base::as_string_view(*fetched_image.png_bytes));
      }
    }
  }
  DispatchMemoryBankChatRequest(std::move(entries), request, save_to_history,
                                std::move(callback));
}

void ContextHubService::DispatchMemoryBankChatRequest(
    std::vector<MemoryBankEntry> entries,
    const optimization_guide::proto::ContextHubRequest& request,
    bool save_to_history,
    MemoryBankChatCallback callback) {
  optimization_guide_remote_model_executor_->ExecuteModel(
      optimization_guide::ModelBasedCapabilityKey::kContextHub, request,
      optimization_guide::ModelExecutionOptions(),
      base::BindOnce(
          &ContextHubService::HandleMemoryBankChatModelExecutionResult,
          weak_factory_.GetWeakPtr(), std::move(entries),
          request.user_command(), save_to_history, std::move(callback)));
}

void ContextHubService::HandleMemoryBankChatModelExecutionResult(
    const std::vector<MemoryBankEntry>& entries,
    const std::string& user_command,
    bool save_to_history,
    MemoryBankChatCallback callback,
    optimization_guide::OptimizationGuideModelExecutionResult result,
    std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry) {
  std::optional<optimization_guide::proto::ContextHubResponse> response;
  if (result.response.has_value()) {
    response = optimization_guide::ParsedAnyMetadata<
        optimization_guide::proto::ContextHubResponse>(*result.response);
  }
  if (!response || !response->has_memory_bank_chat_response()) {
    if (!result.response.has_value() &&
        result.response.error().error() ==
            optimization_guide::OptimizationGuideModelExecutionError::
                ModelExecutionError::kRequestThrottled) {
      std::move(callback).Run(
          "Unable to generate response due to high server load. Please try "
          "again later.",
          {});
      return;
    }
    std::move(callback).Run(std::nullopt, {});
    return;
  }

  const optimization_guide::proto::MemoryBankChatResponse& chat_response =
      response->memory_bank_chat_response();
  std::string text_response = chat_response.text_response();

  std::vector<MemoryBankChatCitation> citations;
  base::flat_set<std::pair<GURL, std::optional<GURL>>> seen_urls;
  for (int32_t index : chat_response.cited_entry_indices()) {
    if (index < 0 || static_cast<size_t>(index) >= entries.size()) {
      continue;
    }
    const MemoryBankEntry& entry = entries[index];
    std::optional<GURL> image_url;
    if (HasHttpImageUrl(entry)) {
      image_url = *entry.image_url;
    }
    if (!entry.url.is_valid() ||
        !seen_urls.insert(std::make_pair(entry.url, image_url)).second) {
      continue;
    }
    MemoryBankChatCitation citation = {
        .title = entry.tab_title.empty() ? entry.url.spec() : entry.tab_title,
        .url = entry.url,
        .image_url = std::move(image_url),
    };
    citations.push_back(std::move(citation));
  }

  if (save_to_history && !text_response.empty()) {
    AddMemoryBankChatHistoryTurn(
        optimization_guide::proto::ChatHistoryTurn::ROLE_USER, user_command);
    AddMemoryBankChatHistoryTurn(
        optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT,
        text_response, citations);
  }

  std::move(callback).Run(std::move(text_response), std::move(citations));
}

void ContextHubService::HandleTabGroupModelExecutionResult(
    std::vector<TabData> tabs,
    GroupTabsCallback callback,
    optimization_guide::OptimizationGuideModelExecutionResult result,
    std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry) {
  std::optional<optimization_guide::proto::ContextHubResponse> response;
  if (result.response.has_value()) {
    response = optimization_guide::ParsedAnyMetadata<
        optimization_guide::proto::ContextHubResponse>(*result.response);
  }
  if (!response || !response->has_group_response()) {
    std::string error_message;
    if (!result.response.has_value() &&
        result.response.error().error() ==
            optimization_guide::OptimizationGuideModelExecutionError::
                ModelExecutionError::kRequestThrottled) {
      error_message =
          "Unable to group tabs due to high server load. Please try again "
          "later.";
    }
    std::move(callback).Run({}, std::move(tabs), std::move(error_message));
    return;
  }

  std::string text_response = response->group_response().text_response();
  if (!text_response.empty()) {
    AddTabGroupChatHistoryTurn(
        optimization_guide::proto::ChatHistoryTurn::ROLE_ASSISTANT,
        text_response);
  }

  std::vector<TabGroupEntry> groups;

  base::flat_map<int64_t, size_t> tab_index_map;
  for (size_t i = 0; i < tabs.size(); ++i) {
    tab_index_map.emplace(tabs[i].id, i);
  }

  for (const optimization_guide::proto::TabGroupMinimal& group_proto :
       response->group_response().minimal_tab_groups()) {
    std::vector<int64_t> valid_tab_ids;
    for (int64_t tab_id : group_proto.tab_ids()) {
      if (tab_index_map.contains(tab_id) &&
          std::ranges::find(valid_tab_ids, tab_id) == valid_tab_ids.end()) {
        valid_tab_ids.push_back(tab_id);
      }
    }

    if (valid_tab_ids.size() >= 2) {
      TabGroupEntry entry;
      entry.label = group_proto.label();
      entry.created_timestamp = base::Time::Now();
      entry.last_accessed_timestamp = entry.created_timestamp;
      for (int64_t tab_id : valid_tab_ids) {
        entry.tab_ids.push_back(tab_id);
        if (tab_index_map.contains(tab_id)) {
          size_t index = tab_index_map.at(tab_id);
          entry.tabs.push_back(std::move(tabs[index]));
          tab_index_map.erase(tab_id);
        }
      }
      groups.push_back(std::move(entry));
    }
  }

  ReplaceTabGroups(groups, base::DoNothing());

  std::vector<TabData> ungrouped_tabs;
  for (context_hub::TabData& tab : tabs) {
    if (tab_index_map.contains(tab.id)) {
      ungrouped_tabs.push_back(std::move(tab));
    }
  }

  std::move(callback).Run(std::move(groups), std::move(ungrouped_tabs),
                          std::move(text_response));
}

void ContextHubService::GroupTabs(std::vector<TabData> tabs,
                                  const std::string& user_command,
                                  GroupTabsCallback callback) {
  GenerateTabGroups(std::move(tabs), user_command, std::move(callback));
}

void ContextHubService::ExecuteSmartSearch(const std::string& query,
                                           SmartSearchCallback callback) {
  personal_context::proto::SmartSearchRequest request_metadata;
  request_metadata.mutable_natural_language_query()->set_input_query(query);

  personal_context::ContextMemoryRequestOptions options;
  options.request_timeout = features::kSmartSearchTimeout.Get();

  personal_context_service_->FetchContext(
      personal_context::proto::CONTEXT_MEMORY_FEATURE_SMART_SEARCH,
      request_metadata, options,
      base::BindOnce(&ContextHubService::OnSmartSearchFetched,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

void ContextHubService::OnSmartSearchFetched(
    SmartSearchCallback callback,
    personal_context::FetchContextResult result) {
  if (!result.response.has_value()) {
    std::move(callback).Run({});
    return;
  }

  personal_context::proto::SmartSearchResponse response;
  if (!response.ParseFromString(result.response.value().value())) {
    std::move(callback).Run({});
    return;
  }

  if (!response.has_natural_language_query()) {
    std::move(callback).Run({});
    return;
  }

  auto* nlq_response = response.mutable_natural_language_query();
  std::vector<personal_context::proto::SmartSearchItem> results;
  results.reserve(nlq_response->items_size());
  for (auto& item : *nlq_response->mutable_items()) {
    personal_context::proto::SmartSearchItem sanitized_item;
    sanitized_item.set_description(item.description());
    for (auto& ref : *item.mutable_source_references()) {
      if (ref.has_drive() || ref.has_gmail() || ref.has_photos()) {
        *sanitized_item.add_source_references() = std::move(ref);
      }
    }
    results.push_back(std::move(sanitized_item));
  }

  std::move(callback).Run(results);
}

void ContextHubService::FetchProjectResume(
    bool force_refresh,
    base::OnceCallback<void(ProjectResumeFetchResult)> callback) {
  if (!project_resume_fetcher_) {
    std::move(callback).Run(ProjectResumeFetchResult());
    return;
  }
  project_resume_fetcher_->Fetch(force_refresh, std::move(callback));
}

void ContextHubService::SetImageFetcherForTesting(
    std::unique_ptr<image_fetcher::ImageFetcher> image_fetcher) {
  CHECK_IS_TEST();
  memory_bank_image_caption_jobs_.clear();
  image_fetcher_ = std::move(image_fetcher);
}

}  // namespace context_hub
