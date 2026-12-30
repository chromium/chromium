// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/content/page_category_classifier_bridge_impl.h"

#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "components/page_content_annotations/content/logical_page_handle.h"
#include "components/page_content_annotations/content/scoped_stage_execution_tracker.h"
#include "components/page_content_annotations/core/on_device_category_classifier.h"
#include "components/page_content_annotations/core/page_embeddings_common.h"
#include "components/passage_embeddings/core/passage_embeddings_types.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "url/gurl.h"

namespace page_content_annotations {

namespace {

// Must match a `PageContentMediatorStageName` variant in
// tools/metrics/histograms/metadata/optimization/histograms.xml.
constexpr char kStageName[] = "PageCategoryClassifier";

}  // namespace

PageCategoryClassifierBridgeImpl::PageCategoryClassifierBridgeImpl(
    Producer<std::vector<PassageEmbedding>>& page_embeddings_producer,
    OnDeviceCategoryClassifier& category_classifier)
    : page_embeddings_producer_(page_embeddings_producer),
      category_classifier_(category_classifier) {
  callbacks_.set_removal_callback(base::BindRepeating(
      &PageCategoryClassifierBridgeImpl::UpdateDemand, base::Unretained(this)));
}

PageCategoryClassifierBridgeImpl::~PageCategoryClassifierBridgeImpl() = default;

base::CallbackListSubscription PageCategoryClassifierBridgeImpl::Subscribe(
    ClassificationCallback callback) {
  base::CallbackListSubscription subscription =
      callbacks_.Add(std::move(callback));
  UpdateDemand();
  return subscription;
}

void PageCategoryClassifierBridgeImpl::UpdateDemand() {
  if (!callbacks_.empty()) {
    if (!embeddings_subscription_) {
      embeddings_subscription_ = page_embeddings_producer_->Subscribe(
          kStageName,
          base::BindRepeating(
              &PageCategoryClassifierBridgeImpl::OnPageEmbeddingsAvailable,
              base::Unretained(this)));
    }
  } else {
    embeddings_subscription_.reset();
  }
}

void PageCategoryClassifierBridgeImpl::OnPageEmbeddingsAvailable(
    LogicalPageHandle& logical_page,
    ScopedStageExecutionTracker tracker,
    const std::vector<PassageEmbedding>& embeddings) {
  const passage_embeddings::Embedding* title_url_embedding = nullptr;
  std::vector<const passage_embeddings::Embedding*> passage_embeddings;
  passage_embeddings.reserve(embeddings.size());
  for (const PassageEmbedding& embedding : embeddings) {
    if (embedding.passage.second == EmbeddingPassageType::kTitleAndUrl) {
      title_url_embedding = &embedding.embedding;
    } else if (embedding.passage.second == EmbeddingPassageType::kPageContent) {
      passage_embeddings.push_back(&embedding.embedding);
    }
  }

  content::RenderFrameHost& main_document =
      logical_page.page().GetMainDocument();
  category_classifier_->ClassifyTextEmbeddings(
      title_url_embedding, passage_embeddings,
      base::BindOnce(&PageCategoryClassifierBridgeImpl::OnCategoriesClassified,
                     weak_ptr_factory_.GetWeakPtr(), logical_page.GetWeakPtr(),
                     std::move(tracker), main_document.GetLastCommittedURL(),
                     main_document.GetPageUkmSourceId()));
}

void PageCategoryClassifierBridgeImpl::OnCategoriesClassified(
    base::WeakPtr<LogicalPageHandle> logical_page,
    ScopedStageExecutionTracker tracker,
    const GURL& url,
    ukm::SourceId source_id,
    base::expected<std::vector<Category>,
                   OnDeviceCategoryClassifier::ClassificationError> result) {
  if (!logical_page || callbacks_.empty()) {
    return;
  }
  if (result.has_value()) {
    tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);
    callbacks_.Notify(url, source_id, *result);
    return;
  }
  switch (result.error()) {
    case OnDeviceCategoryClassifier::ClassificationError::kSkipped:
      tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSkipped);
      break;
    case OnDeviceCategoryClassifier::ClassificationError::kFailed:
      tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kFailed);
      break;
  }
  callbacks_.Notify(url, source_id, std::vector<Category>{});
}

}  // namespace page_content_annotations
