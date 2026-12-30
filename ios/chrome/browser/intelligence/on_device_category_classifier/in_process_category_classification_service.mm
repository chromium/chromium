// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/on_device_category_classifier/in_process_category_classification_service.h"

#import <utility>
#import <vector>

#import "base/check.h"
#import "base/check_op.h"
#import "base/files/file.h"
#import "base/functional/bind.h"
#import "base/strings/strcat.h"
#import "base/task/task_traits.h"
#import "base/task/thread_pool.h"
#import "base/types/optional_util.h"
#import "components/keyed_service/core/service_access_type.h"
#import "components/page_content_annotations/core/page_embeddings_common.h"
#import "components/page_content_annotations/core/simple_page_content_verbalization.h"
#import "components/passage_embeddings/core/passage_embeddings_features.h"

namespace {

constexpr size_t kDefaultCacheCapacity = 50;

std::vector<const passage_embeddings::Embedding*> ToEmbeddingPointers(
    const std::vector<passage_embeddings::Embedding>& embeddings) {
  std::vector<const passage_embeddings::Embedding*> ptrs;
  ptrs.reserve(embeddings.size());
  for (const passage_embeddings::Embedding& embedding : embeddings) {
    ptrs.push_back(&embedding);
  }
  return ptrs;
}

}  // namespace

InProcessCategoryClassificationService::InProcessCategoryClassificationService(
    optimization_guide::OptimizationGuideModelProvider* model_provider)
    : background_task_runner_(
          base::ThreadPool::CreateUpdateableSequencedTaskRunner(
              {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
               base::ThreadPolicy::MUST_USE_FOREGROUND})),
      // Note: `base::Unretained(this)` is safe here because `this` owns both
      // `embedder_wrapper_` and `model_loader_`. Any background tasks initiated
      // by them use their own WeakPtrs, preventing callback invocation after
      // destruction.
      embedder_wrapper_(
          background_task_runner_,
          base::BindRepeating(
              &InProcessCategoryClassificationService::OnEmbedderDisconnect,
              base::Unretained(this))),
      model_loader_(
          model_provider,
          base::BindRepeating(
              &InProcessCategoryClassificationService::OnModelFilesOpened,
              base::Unretained(this)),
          base::BindRepeating(
              &InProcessCategoryClassificationService::OnEmbedderDisconnect,
              base::Unretained(this))),
      model_provider_(model_provider),
      in_memory_embeddings_cache_(kDefaultCacheCapacity) {
  embedder_wrapper_.EnsurePassageEmbedder();
  category_classifier_ =
      std::make_unique<page_content_annotations::OnDeviceCategoryClassifier>(
          model_provider_, this);
}

InProcessCategoryClassificationService::
    ~InProcessCategoryClassificationService() = default;

void InProcessCategoryClassificationService::Shutdown() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  category_classifier_.reset();
  model_loader_.Shutdown();
  model_provider_ = nullptr;
  embedder_wrapper_.Reset();
  request_tracker_.CancelAll();
  in_memory_embeddings_cache_.Clear();
}

bool InProcessCategoryClassificationService::HasCachedEmbeddings(
    const GURL& url) const {
  if (!url.is_valid()) {
    return false;
  }
  return in_memory_embeddings_cache_.Peek(url) !=
         in_memory_embeddings_cache_.end();
}

std::optional<InProcessCategoryClassificationService::CachedEmbeddings>
InProcessCategoryClassificationService::GetCachedEmbeddings(
    const GURL& url) const {
  auto it = in_memory_embeddings_cache_.Peek(url);
  if (it != in_memory_embeddings_cache_.end()) {
    return it->second;
  }
  return std::nullopt;
}

void InProcessCategoryClassificationService::ClassifyWithCachedEmbeddings(
    const GURL& url,
    ukm::SourceId source_id,
    ClassificationCallback callback) {
  if (!url.is_valid()) {
    std::move(callback).Run({});
    return;
  }

  auto cached_it = in_memory_embeddings_cache_.Get(url);
  if (cached_it == in_memory_embeddings_cache_.end()) {
    std::move(callback).Run({});
    return;
  }

  if (request_tracker_.AttachInFlight(url, std::move(callback))) {
    return;
  }

  if (category_classifier_) {
    category_classifier_->ClassifyTextEmbeddings(
        base::OptionalToPtr(cached_it->second.title_url_embedding),
        ToEmbeddingPointers(cached_it->second.passage_embeddings),
        base::BindOnce(
            &InProcessCategoryClassificationService::OnCategoriesClassified,
            weak_ptr_factory_.GetWeakPtr(), url));
  } else {
    request_tracker_.CompleteUrl(url, {});
  }
}

void InProcessCategoryClassificationService::ClassifyPageContext(
    const GURL& url,
    const std::string& title,
    const std::string& page_content,
    ukm::SourceId source_id,
    ClassificationCallback callback) {
  // Desktop's EmbeddingsCandidateGenerator only creates a title/URL candidate
  // when both title and URL are present. If a title/URL embedding is missing,
  // OnDeviceCategoryClassifier skips classification and returns empty results.
  if (!url.is_valid() || title.empty()) {
    std::move(callback).Run({});
    return;
  }

  // In-Memory Cache hit: Reuse existing embeddings without re-embedding.
  if (HasCachedEmbeddings(url)) {
    ClassifyWithCachedEmbeddings(url, source_id, std::move(callback));
    return;
  }

  if (!model_loader_.IsModelLoaded()) {
    request_tracker_.EnqueuePending(
        ClassificationRequestTracker::PendingClassification{
            .url = url,
            .title = title,
            .page_content = page_content,
            .source_id = source_id,
            .callback = std::move(callback),
        });
    return;
  }

  if (request_tracker_.AttachInFlight(url, std::move(callback))) {
    return;
  }

  std::vector<std::string> string_passages;
  std::vector<page_content_annotations::EmbeddingPassageType> passage_types;

  // If no page content is provided, only create a title and URL embedding.
  if (!page_content.empty()) {
    const size_t max_words_per_aggregate_passage =
        passage_embeddings::kMaxWordsPerAggregatePassage.Get();
    const size_t min_words_per_passage =
        passage_embeddings::kMinWordsPerPassage.Get();

    // Create candidate passages matching Desktop's GenerateEmbeddingsCandidates
    // in page_content_annotations/content/embeddings_candidate_generator.cc.
    std::vector<std::string> content_passages =
        page_content_annotations::CreatePassagesFromText(
            page_content, max_words_per_aggregate_passage,
            min_words_per_passage);

    string_passages.reserve(content_passages.size() + 1);
    passage_types.reserve(content_passages.size() + 1);

    for (std::string& passage : content_passages) {
      string_passages.push_back(std::move(passage));
      passage_types.push_back(
          page_content_annotations::EmbeddingPassageType::kPageContent);
    }
  } else {
    string_passages.reserve(1);
    passage_types.reserve(1);
  }

  string_passages.push_back(base::StrCat({title, " - ", url.spec()}));
  passage_types.push_back(
      page_content_annotations::EmbeddingPassageType::kTitleAndUrl);

  embedder_wrapper_.GenerateEmbeddings(
      string_passages,
      base::BindOnce(&InProcessCategoryClassificationService::OnGotEmbeddings,
                     weak_ptr_factory_.GetWeakPtr(), url,
                     std::move(passage_types)));
}

void InProcessCategoryClassificationService::OnGotEmbeddings(
    const GURL& url,
    std::vector<page_content_annotations::EmbeddingPassageType> passage_types,
    std::vector<passage_embeddings::mojom::PassageEmbeddingsResultPtr>
        results) {
  if (results.empty() || !category_classifier_) {
    request_tracker_.CompleteUrl(url, {});
    return;
  }

  // Matches Desktop's
  // PageCategoryClassifierBridgeImpl::OnPageEmbeddingsAvailable in
  // page_category_classifier_bridge_impl.cc.
  std::optional<passage_embeddings::Embedding> title_url_embedding;
  std::vector<passage_embeddings::Embedding> passage_embeddings;
  for (size_t i = 0; i < results.size() && i < passage_types.size(); ++i) {
    if (!results[i] || results[i]->embeddings.empty()) {
      continue;
    }
    if (passage_types[i] ==
        page_content_annotations::EmbeddingPassageType::kTitleAndUrl) {
      title_url_embedding =
          passage_embeddings::Embedding(std::move(results[i]->embeddings));
    } else if (passage_types[i] ==
               page_content_annotations::EmbeddingPassageType::kPageContent) {
      passage_embeddings.emplace_back(std::move(results[i]->embeddings));
    }
  }

  // Store in-memory cached embeddings.
  auto cached_it = in_memory_embeddings_cache_.Put(
      url, CachedEmbeddings{
               .title_url_embedding = std::move(title_url_embedding),
               .passage_embeddings = std::move(passage_embeddings),
           });
  CHECK(cached_it != in_memory_embeddings_cache_.end());

  category_classifier_->ClassifyTextEmbeddings(
      base::OptionalToPtr(cached_it->second.title_url_embedding),
      ToEmbeddingPointers(cached_it->second.passage_embeddings),
      base::BindOnce(
          &InProcessCategoryClassificationService::OnCategoriesClassified,
          weak_ptr_factory_.GetWeakPtr(), url));
}

void InProcessCategoryClassificationService::OnCategoriesClassified(
    const GURL& url,
    base::expected<std::vector<page_content_annotations::Category>,
                   page_content_annotations::OnDeviceCategoryClassifier::
                       ClassificationError> result) {
  request_tracker_.CompleteUrl(url, std::move(result).value_or({}));
}

void InProcessCategoryClassificationService::OnModelFilesOpened(
    base::File embeddings_file,
    base::File sp_file,
    uint32_t window_size,
    int64_t model_version,
    size_t output_size) {
  embedder_wrapper_.LoadModels(
      std::move(embeddings_file), std::move(sp_file), window_size,
      base::BindOnce(
          &InProcessCategoryClassificationService::OnPassageEmbedderLoaded,
          weak_ptr_factory_.GetWeakPtr(), model_version, output_size,
          window_size));
}

void InProcessCategoryClassificationService::OnPassageEmbedderLoaded(
    int64_t model_version,
    size_t output_size,
    uint32_t input_window_size,
    bool success) {
  if (!success) {
    model_loader_.ResetMetadata();
    embedder_wrapper_.Reset();
    // CancelAll drains all pending requests and in-flight callbacks, running
    // each callback with empty results so requests never hang on load failure.
    request_tracker_.CancelAll();
    in_memory_embeddings_cache_.Clear();
    return;
  }

  // Clear stale embeddings from any previous model version.
  in_memory_embeddings_cache_.Clear();

  model_loader_.NotifyEmbedderMetadata(passage_embeddings::EmbedderMetadata(
      model_version, output_size, input_window_size));

  std::vector<ClassificationRequestTracker::PendingClassification> queued =
      request_tracker_.DrainPending();
  for (auto& req : queued) {
    ClassifyPageContext(req.url, req.title, req.page_content, req.source_id,
                        std::move(req.callback));
  }
}

void InProcessCategoryClassificationService::OnEmbedderDisconnect() {
  embedder_wrapper_.Reset();
  model_loader_.ResetMetadata();
  request_tracker_.CancelAll();
  in_memory_embeddings_cache_.Clear();
}

void InProcessCategoryClassificationService::AddObserver(
    passage_embeddings::EmbedderMetadataObserver* observer) {
  model_loader_.AddObserver(observer);
}

void InProcessCategoryClassificationService::RemoveObserver(
    passage_embeddings::EmbedderMetadataObserver* observer) {
  model_loader_.RemoveObserver(observer);
}
