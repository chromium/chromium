// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/content/page_embeddings_service.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <variant>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "components/page_content_annotations/content/embeddings_candidate_generator.h"
#include "components/page_content_annotations/content/logical_page_handle.h"
#include "components/page_content_annotations/content/page_content_extraction_service.h"
#include "components/passage_embeddings/core/passage_embeddings_features.h"
#include "content/public/browser/page.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace page_content_annotations {

namespace {
passage_embeddings::PassagePriority ConvertToPassagePriority(
    PageEmbeddingsService::Priority priority) {
  switch (priority) {
    case PageEmbeddingsService::kUserBlocking:
      return passage_embeddings::kUserInitiated;

    case PageEmbeddingsService::kUrgent:
      return passage_embeddings::kUrgent;

    case PageEmbeddingsService::kDefault:
      return passage_embeddings::kPassive;

    case PageEmbeddingsService::kBackground:
      return passage_embeddings::kLatent;
  }
}

// LINT.IfChange(PageEmbeddingsPriority)
std::string_view PageEmbeddingsPriorityToString(
    PageEmbeddingsService::Priority priority) {
  switch (priority) {
    case PageEmbeddingsService::kUserBlocking:
      return "UserBlocking";
    case PageEmbeddingsService::kUrgent:
      return "Urgent";
    case PageEmbeddingsService::kDefault:
      return "Default";
    case PageEmbeddingsService::kBackground:
      return "Background";
  }
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/histograms.xml:PageEmbeddingsPriority)

// LINT.IfChange(PageEmbeddingsUsageMode)
std::string_view PageEmbeddingsUsageModeToString(
    PageEmbeddingsService::UsageMode usage_mode) {
  switch (usage_mode) {
    case PageEmbeddingsService::kOnDemand:
      return "OnDemand";
    case PageEmbeddingsService::kContinuous:
      return "Continuous";
  }
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/histograms.xml:PageEmbeddingsUsageMode)

// Invokes `on_hidden` once when the observed `WebContents` transitions to
// `HIDDEN`. Owned by `Pending` in `kOnDemand` mode so no observer remains
// attached once computation begins or the logical page is invalidated.
class WebContentsVisibilityObserver : public content::WebContentsObserver {
 public:
  WebContentsVisibilityObserver(content::WebContents* web_contents,
                                base::OnceClosure on_hidden)
      : WebContentsObserver(web_contents), on_hidden_(std::move(on_hidden)) {
    CHECK(on_hidden_);
  }
  ~WebContentsVisibilityObserver() override = default;

  void OnVisibilityChanged(content::Visibility visibility) override {
    if (visibility == content::Visibility::HIDDEN) {
      CHECK(on_hidden_);
      std::move(on_hidden_).Run();
    }
  }

 private:
  base::OnceClosure on_hidden_;
};

}  // namespace

// A warm-up disk fetch for restored tab content is in flight.
struct PageEmbeddingsService::Restoring {};

// Passages have been produced for the page, but embedding computation has not
// yet started.
struct PageEmbeddingsService::Pending {
  std::vector<std::pair<std::string, EmbeddingPassageType>> passages;
  base::TimeTicks queue_time = base::TimeTicks::Now();
  std::unique_ptr<WebContentsVisibilityObserver> visibility_observer;
};

// Embedding computation is currently in progress for the page.
struct PageEmbeddingsService::Computing {
  passage_embeddings::Embedder::Job job;
  base::TimeTicks queue_time;
  Priority priority;
};

// Embeddings have been successfully computed for the page and are available.
struct PageEmbeddingsService::Available {
  std::vector<PassageEmbedding> embeddings;
};

// Embeddings lifecycle state for a logical page load, paired with its handle
// and invalidation subscription. Absence of a `LogicalPageEmbeddings` entry in
// `page_embeddings_` means no embeddings or in-flight work exist for that page
// (e.g., before extraction, after invalidation, no passages found, or
// computation failed).
struct PageEmbeddingsService::LogicalPageEmbeddings {
  using EmbeddingsState =
      std::variant<Restoring, Pending, Computing, Available>;

  LogicalPageEmbeddings(
      base::WeakPtr<LogicalPageHandle> logical_page,
      base::CallbackListSubscription invalidation_subscription,
      EmbeddingsState embeddings_state)
      : logical_page(std::move(logical_page)),
        invalidation_subscription(std::move(invalidation_subscription)),
        embeddings_state(std::move(embeddings_state)) {}
  ~LogicalPageEmbeddings() = default;

  base::WeakPtr<LogicalPageHandle> logical_page;
  base::CallbackListSubscription invalidation_subscription;
  EmbeddingsState embeddings_state;
};

PageEmbeddingsService::Priority
PageEmbeddingsService::Observer::GetDefaultPriority() const {
  return kDefault;
}

PageEmbeddingsService::UsageMode PageEmbeddingsService::Observer::GetUsageMode()
    const {
  return kOnDemand;
}

PageEmbeddingsService::ScopedPriority::ScopedPriority(
    PageEmbeddingsService* service,
    Observer* observer,
    Priority priority)
    : service_(service), observer_(observer) {
  // Only one scoped priority per observer is supported.
  DCHECK_EQ(0u, service_->temporary_priority_.count(observer));

  // We only support raising the priority.
  DCHECK_LT(priority, observer->GetDefaultPriority());

  service_->temporary_priority_[observer] = priority;

  if (priority < service_->current_priority_) {
    service_->current_priority_ = priority;
    service_->UpdateTaskPriorities(service_->current_priority_);
  }
}

PageEmbeddingsService::ScopedPriority::~ScopedPriority() {
  if (!service_) {
    // The object has been moved-from.
    return;
  }

  service_->temporary_priority_.erase(observer_);

  Priority next_priority =
      GetActivePriority(service_->observers_, service_->temporary_priority_);
  if (next_priority != service_->current_priority_) {
    service_->current_priority_ = next_priority;
    service_->UpdateTaskPriorities(service_->current_priority_);
  }
}

PageEmbeddingsService::ScopedPriority::ScopedPriority(ScopedPriority&& other) {
  *this = std::move(other);
}

PageEmbeddingsService::ScopedPriority&
PageEmbeddingsService::ScopedPriority::operator=(ScopedPriority&& other) {
  service_ = other.service_;
  observer_ = other.observer_;

  other.service_ = nullptr;
  other.observer_ = nullptr;

  return *this;
}

PageEmbeddingsService::PageEmbeddingsService(
    EmbeddingCandidatesGenerator candidates_generator,
    PageContentExtractionService* page_content_extraction_service,
    passage_embeddings::Embedder* embedder,
    passage_embeddings::EmbedderMetadataProvider* embedder_metadata_provider)
    : candidates_generator_(candidates_generator),
      embedder_(embedder),
      embedder_metadata_provider_(embedder_metadata_provider),
      page_content_extraction_service_(page_content_extraction_service) {}

PageEmbeddingsService::PageEmbeddingsService(
    PageContentExtractionService* page_content_extraction_service)
    : PageEmbeddingsService(base::BindRepeating(&GenerateEmbeddingsCandidates),
                            page_content_extraction_service,
                            /*embedder=*/nullptr,
                            /*embedder_metadata_provider=*/nullptr) {}

PageEmbeddingsService::~PageEmbeddingsService() = default;

void PageEmbeddingsService::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);

  UpdatePageContentExtractionRegistration();
  UpdateTaskPriorities(GetActivePriority(observers_, temporary_priority_));
  UpdateUsageMode();
}

void PageEmbeddingsService::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);

  UpdatePageContentExtractionRegistration();
  UpdateTaskPriorities(GetActivePriority(observers_, temporary_priority_));
  UpdateUsageMode();
}

base::CallbackListSubscription PageEmbeddingsService::Subscribe(
    ConsumerCallback<std::vector<PassageEmbedding>> callback) {
  return subscriber_registry_.Subscribe(std::move(callback));
}

PageEmbeddingsService::ScopedPriority PageEmbeddingsService::RaisePriority(
    Observer* observer,
    Priority priority) {
  return ScopedPriority(this, observer, priority);
}

void PageEmbeddingsService::ProcessEmbeddingsOnDemand() {
  if (current_usage_mode_ == kContinuous) {
    // In continuous mode all tab embeddings are computed eagerly, so there's
    // nothing to do.
    return;
  }

  // Force the computation of embeddings for all tabs with pending passages
  // (which are deferred while visible in kOnDemand mode).
  for (auto& [page, page_embeddings] : page_embeddings_) {
    if (std::holds_alternative<Pending>(page_embeddings.embeddings_state)) {
      ComputeEmbeddings(page_embeddings);
    }
  }
}

template <typename StateT>
PageEmbeddingsService::LogicalPageEmbeddings&
PageEmbeddingsService::InsertLogicalPageEmbeddings(
    LogicalPageHandle& logical_page,
    StateT initial_state) {
  base::WeakPtr<LogicalPageHandle> logical_page_ptr = logical_page.GetWeakPtr();
  // `base::Unretained(this)` and `std::cref(logical_page.page())` are safe: the
  // subscription is owned by the `page_embeddings_` entry (so destroying `this`
  // or erasing the entry cancels the callback), and `~LogicalPageHandle()` runs
  // while `content::Page` is still alive.
  auto [it, inserted] = page_embeddings_.try_emplace(
      raw_ref(logical_page.page()), logical_page_ptr,
      logical_page.RegisterInvalidatedCallback(base::BindOnce(
          &PageEmbeddingsService::OnLogicalPageInvalidated,
          base::Unretained(this), std::cref(logical_page.page()))),
      std::move(initial_state));
  CHECK(inserted);
  return it->second;
}

void PageEmbeddingsService::WarmupEmbeddingsForRestoredTab(
    content::WebContents* web_contents,
    int64_t tab_id) {
  if (!web_contents || !page_content_extraction_service_ ||
      !page_content_extraction_service_->IsOnDiskCacheEnabled()) {
    return;
  }
  content::Page& page = web_contents->GetPrimaryPage();
  if (page_embeddings_.contains(page)) {
    return;
  }

  LogicalPageEmbeddings& page_embeddings = InsertLogicalPageEmbeddings(
      page_content_extraction_service_->GetOrCreateLogicalPageHandle(page),
      Restoring{});

  page_content_extraction_service_->GetPageContentFromOnDiskCache(
      tab_id,
      base::BindOnce(&PageEmbeddingsService::OnRestoredPageContentFetched,
                     weak_ptr_factory_.GetWeakPtr(),
                     page_embeddings.logical_page));
}

std::vector<PassageEmbedding> PageEmbeddingsService::GetEmbeddings(
    content::Page& page) const {
  const auto loc = page_embeddings_.find(page);
  if (loc == page_embeddings_.end()) {
    return {};
  }
  if (const auto* available =
          std::get_if<Available>(&loc->second.embeddings_state)) {
    return available->embeddings;
  }
  return {};
}

passage_embeddings::EmbedderMetadataProvider*
PageEmbeddingsService::GetEmbedderMetadataProvider() {
  return embedder_metadata_provider_;
}

void PageEmbeddingsService::OnSubscribersChanged() {
  UpdatePageContentExtractionRegistration();
  UpdateUsageMode();
}

void PageEmbeddingsService::OnPageContentDelivered(
    LogicalPageHandle& logical_page,
    const PageContent& page_content) {
  if (!IsPageContentValid(page_content)) {
    return;
  }

  content::Page& page = logical_page.page();
  auto* const web_contents =
      content::WebContents::FromRenderFrameHost(&page.GetMainDocument());

  // Clear any prior state (cancelling an in-flight job, if any) before
  // generating new candidate passages.
  if (auto loc = page_embeddings_.find(page); loc != page_embeddings_.end()) {
    page_embeddings_.erase(loc);
  }

  std::vector<std::pair<std::string, EmbeddingPassageType>> pending_passages =
      candidates_generator_.Run(
          page_content,
          std::visit(absl::Overload{
                         [](RefCountedAnnotatedPageContentPtr) {
                           return passage_embeddings::kMaxPassagesPerPage.Get();
                         },
                         [](RefCountedPDFTextPtr) {
                           return passage_embeddings::kMaxPassagesFromPDF.Get();
                         }},
                     page_content),
          base::UTF16ToUTF8(web_contents->GetTitle()),
          web_contents->GetLastCommittedURL().spec());

  if (pending_passages.empty()) {
    return;
  }

  LogicalPageEmbeddings& page_embeddings = InsertLogicalPageEmbeddings(
      logical_page, Pending{.passages = std::move(pending_passages)});

  if (current_usage_mode_ == kContinuous ||
      web_contents->GetVisibility() == content::Visibility::HIDDEN) {
    // The WebContents may have transitioned from visible to hidden by the
    // time we received the passages, so compute embeddings.
    ComputeEmbeddings(page_embeddings);
  } else {
    std::get<Pending>(page_embeddings.embeddings_state).visibility_observer =
        std::make_unique<WebContentsVisibilityObserver>(
            web_contents,
            base::BindOnce(&PageEmbeddingsService::ComputeEmbeddingsOnHide,
                           weak_ptr_factory_.GetWeakPtr(),
                           page_embeddings.logical_page));
  }
}

void PageEmbeddingsService::OnLogicalPageInvalidated(
    const content::Page& page) {
  auto loc = page_embeddings_.find(page);
  CHECK(loc != page_embeddings_.end());
  CHECK(!loc->second.logical_page);
  page_embeddings_.erase(loc);
}

void PageEmbeddingsService::UpdatePageContentExtractionRegistration() {
  if (!page_content_extraction_service_ || !embedder_) {
    return;
  }
  if (!observers_.empty() || subscriber_registry_.HasSubscribers()) {
    if (!page_content_extraction_subscription_) {
      page_content_extraction_subscription_ =
          page_content_extraction_service_->Subscribe(base::BindRepeating(
              &PageEmbeddingsService::OnPageContentDelivered,
              base::Unretained(this)));
    }
  } else {
    page_content_extraction_subscription_.reset();
  }
}

void PageEmbeddingsService::UpdateUsageMode() {
  const UsageMode next_usage_mode =
      GetActiveUsageMode(observers_, subscriber_registry_.HasSubscribers());
  if (next_usage_mode > current_usage_mode_ && next_usage_mode == kContinuous) {
    // Compute embeddings eagerly for all tabs with pending passages, to ensure
    // that they are available.
    for (auto& [page, page_embeddings] : page_embeddings_) {
      if (std::holds_alternative<Pending>(page_embeddings.embeddings_state)) {
        ComputeEmbeddings(page_embeddings);
      }
    }
  }
  current_usage_mode_ = next_usage_mode;
}

void PageEmbeddingsService::ComputeEmbeddings(
    LogicalPageEmbeddings& page_embeddings) {
  CHECK(page_embeddings.logical_page);
  auto* pending = std::get_if<Pending>(&page_embeddings.embeddings_state);
  CHECK(pending);

  std::vector<std::pair<std::string, EmbeddingPassageType>> passages =
      std::move(pending->passages);
  base::TimeTicks queue_time = pending->queue_time;

  std::vector<EmbeddingPassageType> passage_types;
  passage_types.reserve(passages.size());
  std::vector<std::string> string_passages;
  string_passages.reserve(passages.size());
  for (const auto& passage : passages) {
    string_passages.push_back(passage.first);
    passage_types.push_back(passage.second);
  }

  page_embeddings.embeddings_state =
      Computing{.job = embedder_->ComputePassagesEmbeddings(
                    ConvertToPassagePriority(current_priority_),
                    std::move(string_passages),
                    base::BindOnce(&PageEmbeddingsService::OnEmbeddingsComputed,
                                   weak_ptr_factory_.GetWeakPtr(),
                                   std::move(passage_types),
                                   page_embeddings.logical_page)),
                .queue_time = queue_time,
                .priority = current_priority_};
}

void PageEmbeddingsService::ComputeEmbeddingsOnHide(
    base::WeakPtr<LogicalPageHandle> logical_page) {
  CHECK_EQ(current_usage_mode_, kOnDemand);
  CHECK(logical_page);
  auto loc = page_embeddings_.find(logical_page->page());
  CHECK(loc != page_embeddings_.end());
  CHECK_EQ(loc->second.logical_page.get(), logical_page.get());
  ComputeEmbeddings(loc->second);
}

void PageEmbeddingsService::OnEmbeddingsComputed(
    std::vector<EmbeddingPassageType> passage_types,
    base::WeakPtr<LogicalPageHandle> logical_page,
    std::vector<std::string> passage_strings,
    std::vector<passage_embeddings::Embedding> embeddings,
    uint64_t job_id,
    passage_embeddings::ComputeEmbeddingsStatus status) {
  if (!logical_page) {
    // The page was destroyed or its logical page handle was invalidated while
    // computing the embeddings.
    return;
  }

  const auto loc = page_embeddings_.find(logical_page->page());

  // Ignore stale embeddings from previously cancelled jobs.
  if (loc == page_embeddings_.end()) {
    return;
  }
  CHECK_EQ(loc->second.logical_page.get(), logical_page.get());

  auto* computing = std::get_if<Computing>(&loc->second.embeddings_state);
  if (!computing || computing->job.id() != job_id) {
    return;
  }

  if (status != passage_embeddings::ComputeEmbeddingsStatus::kSuccess) {
    page_embeddings_.erase(loc);
    return;
  }

  base::UmaHistogramLongTimes(
      base::StrCat({"OptimizationGuide.PageEmbeddings.Job.TotalDuration.",
                    PageEmbeddingsUsageModeToString(current_usage_mode_), ".",
                    PageEmbeddingsPriorityToString(computing->priority)}),
      base::TimeTicks::Now() - computing->queue_time);

  CHECK_EQ(passage_types.size(), embeddings.size());
  CHECK_EQ(passage_strings.size(), embeddings.size());

  std::vector<PassageEmbedding> passage_embeddings;
  passage_embeddings.reserve(passage_types.size());
  for (size_t i = 0; i < passage_types.size(); ++i) {
    passage_embeddings.emplace_back(
        std::make_pair(std::move(passage_strings[i]),
                       std::move(passage_types[i])),
        std::move(embeddings[i]));
  }
  auto* available = &loc->second.embeddings_state.emplace<Available>(
      Available{.embeddings = std::move(passage_embeddings)});

  for (Observer& observer : observers_) {
    observer.OnPageEmbeddingsAvailable(logical_page->page());
    if (!logical_page) {
      return;
    }
    const auto current_loc = page_embeddings_.find(logical_page->page());
    if (current_loc == page_embeddings_.end()) {
      return;
    }
    CHECK_EQ(current_loc->second.logical_page.get(), logical_page.get());
    available = std::get_if<Available>(&current_loc->second.embeddings_state);
    if (!available) {
      return;
    }
  }

  if (subscriber_registry_.HasSubscribers()) {
    const std::vector<PassageEmbedding> embeddings_copy = available->embeddings;
    subscriber_registry_.Notify(*logical_page, embeddings_copy);
  }
}

void PageEmbeddingsService::OnRestoredPageContentFetched(
    base::WeakPtr<LogicalPageHandle> logical_page,
    std::optional<optimization_guide::proto::PageContext> page_context) {
  if (!logical_page) {
    return;
  }
  auto loc = page_embeddings_.find(logical_page->page());
  if (loc == page_embeddings_.end()) {
    return;
  }
  CHECK_EQ(loc->second.logical_page.get(), logical_page.get());
  LogicalPageEmbeddings& page_embeddings = loc->second;
  if (!std::holds_alternative<Restoring>(page_embeddings.embeddings_state)) {
    return;
  }

  if (!page_context.has_value() ||
      !page_context->has_annotated_page_content()) {
    page_embeddings_.erase(loc);
    return;
  }

  auto apc_data = base::MakeRefCounted<RefCountedAnnotatedPageContent>(
      std::move(*page_context->mutable_annotated_page_content()));
  std::vector<std::pair<std::string, EmbeddingPassageType>> pending_passages =
      candidates_generator_.Run(apc_data,
                                passage_embeddings::kMaxPassagesPerPage.Get(),
                                page_context->title(), page_context->url());

  if (!pending_passages.empty()) {
    page_embeddings.embeddings_state = Pending{
        .passages = std::move(pending_passages),
    };
    ComputeEmbeddings(page_embeddings);
  } else {
    page_embeddings_.erase(loc);
  }
}

// static
PageEmbeddingsService::Priority PageEmbeddingsService::GetActivePriority(
    const base::ObserverList<Observer>& observers,
    const std::map<Observer*, Priority>& temporary_priority) {
  const Priority highest_default_priority = std::transform_reduce(
      observers.begin(), observers.end(), kDefault,
      [](Priority p1, Priority p2) { return std::min(p1, p2); },
      [](const Observer& observer) { return observer.GetDefaultPriority(); });

  return std::transform_reduce(
      temporary_priority.begin(), temporary_priority.end(),
      highest_default_priority,
      [](Priority p1, Priority p2) { return std::min(p1, p2); },
      [](const std::map<Observer*, Priority>::value_type& pair) {
        return pair.second;
      });
}

void PageEmbeddingsService::UpdateTaskPriorities(Priority priority) {
  if (current_priority_ == priority) {
    return;
  }

  current_priority_ = priority;

  std::set<uint64_t> job_ids;
  for (const auto& [page, page_embeddings] : page_embeddings_) {
    if (auto* computing =
            std::get_if<Computing>(&page_embeddings.embeddings_state)) {
      job_ids.insert(computing->job.id());
    }
  }

  if (!job_ids.empty()) {
    embedder_->ReprioritizeJobs(ConvertToPassagePriority(priority), job_ids);
  }
}

// static
PageEmbeddingsService::UsageMode PageEmbeddingsService::GetActiveUsageMode(
    const base::ObserverList<Observer>& observers,
    bool has_subscribers) {
  if (has_subscribers) {
    return kContinuous;
  }
  return std::transform_reduce(
      observers.begin(), observers.end(), kOnDemand,
      [](UsageMode u1, UsageMode u2) { return std::max(u1, u2); },
      [](const Observer& observer) { return observer.GetUsageMode(); });
}

}  // namespace page_content_annotations
