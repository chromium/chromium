// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/tab_observation_controller.h"

#import <cstdint>
#import <optional>
#import <string>
#import <utility>

#import "base/barrier_callback.h"
#import "base/base64.h"
#import "base/check.h"
#import "base/check_deref.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/location.h"
#import "base/memory/ptr_util.h"
#import "base/task/sequenced_task_runner.h"
#import "components/actor/core/aggregated_journal.h"
#import "components/actor/core/journal_details_builder.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/default_page_context_wrapper_factory.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_config.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_factory.h"
#import "ios/web/public/web_state.h"
#import "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#import "url/gurl.h"

namespace actor {

namespace {

// JPEG quality of tab observation screenshots. Desktop encodes actor
// screenshots as libjpeg quality 40 by default. UIKit's quality scale differs,
// so 0.4 gives somewhat larger, higher-quality images than desktop.
constexpr float kScreenshotJpegQuality = 0.4f;

}  // namespace

TabObservationController::PendingObservation::PendingObservation(
    PageContextWrapper* wrapper,
    std::unique_ptr<AggregatedJournal::PendingAsyncEntry> journal_entry)
    : wrapper(wrapper), journal_entry(std::move(journal_entry)) {}

TabObservationController::PendingObservation::~PendingObservation() = default;

TabObservationController::TabObservationController(
    ActorTaskId task_id,
    AggregatedJournal* journal,
    PageContextWrapperFactory* page_context_wrapper_factory)
    : task_id_(task_id),
      journal_(CHECK_DEREF(journal)),
      page_context_wrapper_factory_(
          page_context_wrapper_factory
              ? *page_context_wrapper_factory
              : DefaultPageContextWrapperFactory::GetInstance()) {}

TabObservationController::~TabObservationController() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  weak_ptr_factory_.InvalidateWeakPtrs();
  // End per-tab spans before the enclosing batch span so slices stay nested.
  pending_observations_.clear();
  batch_observation_entry_.reset();
}

// static
std::unique_ptr<TabObservationController> TabObservationController::ObserveTab(
    ActorTaskId task_id,
    AggregatedJournal* journal,
    web::WebState* web_state,
    SingleObservationCallback callback,
    PageContextWrapperFactory* page_context_wrapper_factory) {
  CHECK(journal);
  CHECK(web_state);
  CHECK(callback);
  auto controller = base::WrapUnique(new TabObservationController(
      task_id, journal, page_context_wrapper_factory));
  controller->StartTabObservation(
      web_state,
      base::BindOnce(&TabObservationController::OnSingleObservationComplete,
                     controller->weak_ptr_factory_.GetWeakPtr(),
                     std::move(callback)));
  return controller;
}

// static
std::unique_ptr<TabObservationController> TabObservationController::ObserveTabs(
    ActorTaskId task_id,
    AggregatedJournal* journal,
    const std::vector<web::WebState*>& web_states,
    mojom::ActionResultCode result_code,
    BatchObservationCallback callback,
    PageContextWrapperFactory* page_context_wrapper_factory) {
  CHECK(journal);
  CHECK(callback);
  CHECK(!web_states.empty());
  absl::flat_hash_set<web::WebStateID> seen_ids;
  seen_ids.reserve(web_states.size());
  for (web::WebState* web_state : web_states) {
    CHECK(web_state);
    CHECK(seen_ids.insert(web_state->GetUniqueIdentifier()).second);
  }
  auto controller = base::WrapUnique(new TabObservationController(
      task_id, journal, page_context_wrapper_factory));
  controller->StartTabsObservation(web_states, result_code,
                                   std::move(callback));
  return controller;
}

void TabObservationController::StartTabsObservation(
    const std::vector<web::WebState*>& web_states,
    mojom::ActionResultCode result_code,
    BatchObservationCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Spans every tab observation of this batch so that each
  // `RequestTabObservation` slice nests under it on the Browser track, as on
  // Desktop. iOS always captures the screenshot and the APC, so the observation
  // never skips them.
  batch_observation_entry_ = journal_->CreatePendingAsyncEntry(
      GURL(), task_id_, MakeBrowserTrackUUID(task_id_),
      "TabObservationController",
      JournalDetailsBuilder()
          .Add("result_code", result_code)
          .Add("skip_async_observation_information", false)
          .Build());

  auto barrier = base::BarrierCallback<std::unique_ptr<TabObservationResponse>>(
      web_states.size(),
      base::BindOnce(&TabObservationController::OnBatchObservationComplete,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));

  for (web::WebState* web_state : web_states) {
    StartTabObservation(web_state, barrier);
  }
}

void TabObservationController::StartTabObservation(
    web::WebState* web_state,
    SingleObservationCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const web::WebStateID web_state_id = web_state->GetUniqueIdentifier();
  const GURL last_committed_url = web_state->GetLastCommittedURL();
  auto [web_state_it, web_state_inserted] =
      observed_web_states_.try_emplace(web_state_id, web_state->GetWeakPtr());
  CHECK(web_state_inserted);
  std::unique_ptr<AggregatedJournal::PendingAsyncEntry> journal_entry =
      journal_->CreatePendingAsyncEntry(
          last_committed_url, task_id_, MakeBrowserTrackUUID(task_id_),
          "RequestTabObservation", /*details=*/{});

  // Includes Autofill annotations and paid content markers, like desktop.
  // Cross-site frames stay excluded: they are redacted in the APC and
  // recorded in `ScreenshotInfo.iframe_info` for server-side blackout.
  // TODO(crbug.com/590593880): Include cross-site frames, like desktop, once
  // `ScreenshotInfo.iframe_info` covers all grafted iframes, so the server can
  // still black out cross-site frames in the screenshot.
  PageContextWrapperConfigBuilder builder;
  builder.SetDefaultRichExtraction(true);
  builder.SetUseRichExtractionWithActionable(true);
  builder.SetIncludeSameSiteOnly(true);
  builder.SetExtractAutofill(true);
  builder.SetSnapshotCachePolicy(
      PageContextWrapperConfig::SnapshotCachePolicy::kBypassCache);
  if (IsActorTabObservationScreenshotJpegEnabled()) {
    builder.SetScreenshotFormat(
        PageContextWrapperConfig::ScreenshotFormat::kJpeg);
    builder.SetScreenshotQuality(kScreenshotJpegQuality);
  }
  PageContextWrapperConfig config = builder.Build();

  PageContextWrapper* page_context_wrapper = nil;
  @autoreleasepool {
    // Drain the autoreleased return from `Create()` so `pending_observations_`
    // is the sole owner and destruction cancels extraction immediately.
    page_context_wrapper = page_context_wrapper_factory_->Create(
        web_state, std::move(config),
        base::BindOnce(
            &TabObservationController::OnPageContextExtractionComplete,
            weak_ptr_factory_.GetWeakPtr(), web_state_id, last_committed_url,
            std::move(callback)));
  }

  auto [it, inserted] = pending_observations_.try_emplace(
      web_state_id, page_context_wrapper, std::move(journal_entry));
  CHECK(inserted);

  page_context_wrapper.shouldGetAnnotatedPageContent = YES;
  page_context_wrapper.shouldGetSnapshot = YES;
  [page_context_wrapper populatePageContextFieldsAsyncWithTimeout:
                            GetActorTabObservationPageContextTimeout()];
}

void TabObservationController::OnPageContextExtractionComplete(
    web::WebStateID web_state_id,
    const GURL& last_committed_url,
    SingleObservationCallback callback,
    PageContextWrapperCallbackResponse response) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = pending_observations_.find(web_state_id);
  CHECK(it != pending_observations_.end());
  std::string screenshot_mime_type =
      it->second.wrapper.config.screenshot_mime_type();
  std::unique_ptr<AggregatedJournal::PendingAsyncEntry> pending_journal_entry =
      std::move(it->second.journal_entry);
  pending_observations_.erase(it);

  CHECK(pending_journal_entry);
  if (response.has_value() && response.value()) {
    const optimization_guide::proto::PageContext& page_context =
        *response.value();
    if (page_context.has_annotated_page_content()) {
      const auto& apc = page_context.annotated_page_content();
      std::vector<uint8_t> buffer(apc.ByteSizeLong());
      if (apc.SerializeToArray(buffer.data(), buffer.size())) {
        journal_->LogAnnotatedPageContent(last_committed_url, task_id_, buffer);
      }
    }
    if (page_context.has_tab_screenshot()) {
      std::optional<std::vector<uint8_t>> decoded_screenshot =
          base::Base64Decode(page_context.tab_screenshot());
      if (decoded_screenshot.has_value()) {
        journal_->LogScreenshot(last_committed_url, task_id_,
                                screenshot_mime_type, *decoded_screenshot,
                                /*iframe_data=*/std::nullopt);
      }
    }
    pending_journal_entry->EndEntry({});
  } else {
    pending_journal_entry->EndEntry(
        JournalDetailsBuilder()
            .AddError("Failed to extract page context")
            .Build());
  }

  auto observation = std::make_unique<TabObservationResponse>(
      web_state_id, std::move(response), /*web_state_exists=*/true);
  observation->screenshot_mime_type = std::move(screenshot_mime_type);

  // Posted because `PageContextWrapper` may complete synchronously (e.g. for
  // pages that cannot be extracted), so the caller is never re-entered.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&TabObservationController::DeliverObservation,
                                weak_ptr_factory_.GetWeakPtr(),
                                std::move(callback), std::move(observation)));
}

void TabObservationController::DeliverObservation(
    SingleObservationCallback callback,
    std::unique_ptr<TabObservationResponse> response) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Last statement: the callback may destroy this controller.
  std::move(callback).Run(std::move(response));
}

void TabObservationController::OnSingleObservationComplete(
    SingleObservationCallback callback,
    std::unique_ptr<TabObservationResponse> response) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (response) {
    CacheObservedPageContent(*response);
  }
  // Last statement: the callback may destroy this controller.
  std::move(callback).Run(std::move(response));
}

void TabObservationController::OnBatchObservationComplete(
    BatchObservationCallback callback,
    std::vector<std::unique_ptr<TabObservationResponse>> responses) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(batch_observation_entry_);
  // End the slice before replying so it only covers the observation.
  batch_observation_entry_->EndEntry(/*details=*/{});
  batch_observation_entry_.reset();
  for (const std::unique_ptr<TabObservationResponse>& response : responses) {
    if (response) {
      CacheObservedPageContent(*response);
    }
  }
  // Last statement: the callback may destroy this controller.
  std::move(callback).Run(std::move(responses));
}

void TabObservationController::CacheObservedPageContent(
    const TabObservationResponse& response) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!response.page_context_response.has_value()) {
    return;
  }
  const optimization_guide::proto::PageContext* page_context =
      response.page_context_response.value().get();
  if (!page_context || !page_context->has_annotated_page_content()) {
    return;
  }
  auto it = observed_web_states_.find(response.tab_id);
  if (it == observed_web_states_.end()) {
    return;
  }
  base::WeakPtr<web::WebState> web_state = it->second;
  if (!web_state || web_state->IsBeingDestroyed()) {
    return;
  }
  if (ActorTabHelper* tab_helper =
          ActorTabHelper::FromWebState(web_state.get())) {
    tab_helper->DidObserveContent(page_context->annotated_page_content());
  }
}

}  // namespace actor
