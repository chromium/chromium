// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/accessibility/read_anything/read_anything_app_controller.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/fixed_flat_map.h"
#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "base/json/json_writer.h"
#include "base/json/string_escape.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/metrics_hashes.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/common/read_anything/read_anything.mojom-shared.h"
#include "chrome/common/read_anything/read_anything_util.h"
#include "chrome/renderer/accessibility/ax_tree_distiller.h"
#include "chrome/renderer/accessibility/phrase_segmentation/dependency_parser_model.h"
#include "chrome/renderer/accessibility/read_anything/read_anything_app_model.h"
#include "chrome/renderer/accessibility/read_anything/read_anything_distiller.h"
#include "chrome/renderer/accessibility/read_anything/read_anything_distiller_factory.h"
#include "chrome/renderer/accessibility/read_anything/read_anything_node_utils.h"
#include "chrome/renderer/accessibility/read_anything/read_anything_text_aligner.h"
#include "components/language/core/common/locale_util.h"
#include "components/translate/core/common/translate_features.h"
#include "content/public/renderer/chrome_object_extensions_utils.h"
#include "content/public/renderer/render_frame.h"
#include "content/public/renderer/render_thread.h"
#include "gin/converter.h"
#include "gin/dictionary.h"
#include "gin/object_template_builder.h"
#include "services/metrics/public/cpp/mojo_ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/scheduler/web_agent_group_scheduler.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/skia/include/core/SkColorType.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_event.h"
#include "ui/accessibility/ax_location_and_scroll_updates.h"
#include "ui/accessibility/ax_node.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/ax_selection.h"
#include "ui/accessibility/ax_serializable_tree.h"
#include "ui/accessibility/ax_tree.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/ax_tree_serializer.h"
#include "ui/accessibility/ax_tree_update.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/url_util.h"
#include "v8/include/cppgc/allocation.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-cppgc.h"
#include "v8/include/v8-microtask-queue.h"
#include "v8/include/v8-typed-array.h"

namespace {

using ReadabilityDistillationReason =
    read_anything::mojom::ReadabilityDistillationReason;

// The amount of time after a new page has been opened in reading mode that
// reading mode waits before logging whether the distillation was successful,
// the distillation failed, or the distillation is still processing.
constexpr int kDistillationLoggingDelayMs = 5000;

constexpr char kUndeterminedLocale[] = "und";

// The number of seconds to wait before distilling after a user has stopped
// entering text into a richly editable text field.
const double kPostInputDistillSeconds = 1.5;

// The amount of time after a distillation for a PDF to wait before drawing.
const int kPdfDrawDebounceMs = 500;

template <typename T>
  requires(std::is_enum_v<T> &&
           requires {
             T::kMinValue;
             T::kMaxValue;
           })
std::optional<T> ToEnum(int value) {
  if (value >= std::to_underlying(T::kMinValue) &&
      value <= std::to_underlying(T::kMaxValue)) {
    return static_cast<T>(value);
  }
  return std::nullopt;
}

}  // namespace

// static
gin::WrapperInfo ReadAnythingAppController::kWrapperInfo = {
    {gin::kEmbedderNativeGin},
    gin::kReadAnythingAppController};

// static
ReadAnythingAppController* ReadAnythingAppController::Install(
    content::RenderFrame* render_frame) {
  v8::Isolate* isolate =
      render_frame->GetWebFrame()->GetAgentGroupScheduler()->Isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context =
      render_frame->GetWebFrame()->MainWorldScriptContext();
  if (context.IsEmpty()) {
    return nullptr;
  }
  v8::MicrotasksScope microtask_scope(isolate, context->GetMicrotaskQueue(),
                                      v8::MicrotasksScope::kDoNotRunMicrotasks);

  v8::Context::Scope context_scope(context);

  ReadAnythingAppController* controller =
      cppgc::MakeGarbageCollected<ReadAnythingAppController>(
          isolate->GetCppHeap()->GetAllocationHandle(), render_frame);

  v8::Local<v8::Value> controller_v8;
  if (!controller->GetWrapper(isolate).ToLocal(&controller_v8)) {
    return nullptr;
  }

  v8::Local<v8::Object> chrome =
      content::GetOrCreateChromeObject(isolate, context);
  chrome->Set(context, gin::StringToV8(isolate, "readingMode"), controller_v8)
      .Check();
  return controller;
}

ReadAnythingAppController::ReadAnythingAppController(
    content::RenderFrame* render_frame)
    : content::RenderFrameObserver(render_frame) {
  post_user_entry_draw_timer_ = std::make_unique<base::RetainingOneShotTimer>(
      FROM_HERE, base::Seconds(kPostInputDistillSeconds),
      base::BindRepeating(
          &ReadAnythingAppController::OnPostUserEntryDrawTimerFired,
          weak_ptr_factory_.GetWeakPtr()));
  pdf_draw_debouncer_ = std::make_unique<base::RetainingOneShotTimer>(
      FROM_HERE, base::Milliseconds(kPdfDrawDebounceMs),
      base::BindRepeating(&ReadAnythingAppController::OnPdfDebounceFinished,
                          weak_ptr_factory_.GetWeakPtr()));
  renderer_load_triggered_time_ms_ = base::TimeTicks::Now();
  if (features::IsReadAnythingDistillerRefactorEnabled()) {
    distiller_factory_ = std::make_unique<ReadAnythingDistillerFactory>(
        render_frame,
        base::BindRepeating(&ReadAnythingAppModel::is_screen_ai_service_ready,
                            base::Unretained(&model_)),
        base::BindRepeating(
            &ReadAnythingAppController::RequestReadabilityDistillation,
            weak_ptr_factory_.GetWeakPtr()));
  } else {
    distiller_ = std::make_unique<AXTreeDistiller>(
        render_frame,
        base::BindRepeating(&ReadAnythingAppController::OnAXTreeDistilled,
                            weak_ptr_factory_.GetWeakPtr()));
  }
  // TODO(crbug.com/40915547): Use a global ukm recorder instance instead.
  mojo::Remote<ukm::mojom::UkmRecorderFactory> factory;
  content::RenderThread::Get()->BindHostReceiver(
      factory.BindNewPipeAndPassReceiver());
  ukm_recorder_ = ukm::MojoUkmRecorder::Create(*factory);

  model_observer_.Observe(&model_);
  self_ = this;
}

ReadAnythingAppController::~ReadAnythingAppController() {
  post_user_entry_draw_timer_->Stop();
  pdf_draw_debouncer_->Stop();
}

void ReadAnythingAppController::OnDestruct() {
  distiller_factory_.reset();
  active_distiller_.reset();
  self_.Clear();
}

void ReadAnythingAppController::OnNodeWillBeDeleted(ui::AXTree* tree,
                                                    ui::AXNode* node) {
  // Node deletions are ignored for Readability because the Readability panel
  // renders a static HTML snapshot and does not dynamically update its content
  // on individual node deletions. The static DOM-to-AX mapping is still used
  // for selection/links/read aloud:
  // - Selection: If the deleted node is inside the selection range, selection
  //   works normally. If the deleted node is the start or end of the selection,
  //   the renderer's OnSelectionChange returns early and selection sync is
  //   skipped.
  // - Links: The browser ignores click events on non-existent node IDs.
  // - Read Aloud: Text remains in the side panel's DOM and continues to be
  //   read.
  //
  // PDFs also ignore node deletions because PDFs are static. Because of how
  // PDF accessibility is handled for non-reading mode ATs, opening a menu
  // will cause OnNodeWillBeDeleted to be called, which causes the entire
  // tree to be cleared, and since the menu content isn't distillable
  // in reading mode, reading mode can switch from being fully distilled to
  // the empty state page just because a menu has been opened. To avoid this,
  // maintain the original distillation on PDFs by ignoring OnNodeWillBeDeleted.
  // When the menu is closed, the PDF will be redistilled with a
  // SUBTREE_CREATED.
  //
  // TODO(crbug.com/538746675): Investigate whether this and the readability
  // check in OnNodeDeleted are the right solution or if it impacts selection
  // too much.
  if (model_.is_readability_next_distillation_method() ||
      tree->GetAXTreeID() != model_.active_tree_id() || model_.IsPdf()) {
    return;
  }
  ui::AXNodeID node_id = CHECK_DEREF(node).id();
  if (model_.OnNodeWillBeDeleted(node_id)) {
    if (!read_aloud_model_.speech_playing()) {
      ExecuteJavaScript("chrome.readingMode.onNodeWillBeDeleted(" +
                        base::ToString(node_id) + ")");
    }
  }
}

void ReadAnythingAppController::OnNodeDeleted(ui::AXTree* tree,
                                              ui::AXNodeID node_id) {
  // Node deletions are ignored for Readability because the Readability panel
  // renders a static HTML snapshot and does not dynamically update its content.
  if (model_.is_readability_next_distillation_method() ||
      tree->GetAXTreeID() != model_.active_tree_id()) {
    return;
  }

  if (!model_.OnNodeDeleted(node_id)) {
    return;
  }

  // For Google Docs, we extract text from the "annotated canvas" element
  // nodes, which hold the currently visible text on screen. As the user
  // scrolls, these canvas elements are dynamically updated, resulting in
  // frequent calls to OnNodeDeleted. We found that redrawing content in the
  // Reading Model panel after node deletion during scrolling can lead to
  // unexpected behavior (e.g., an empty side panel). Therefore, Google Docs
  // require special handling to ensure correct text extraction and avoid
  // these issues.
  if (!model_.displayed_nodes_pending_deletion().empty() || IsGoogleDocs()) {
    return;
  }

  // Instead of redrawing everything, inform the webui that the node is being
  // deleted and it will adjust on that side. See OnNodeWillBeDeleted.
  if (model_.has_selection()) {
    DrawSelection();
  }
}

void ReadAnythingAppController::OnTreeDataChanged(
    ui::AXTree* tree,
    const ui::AXTreeData& old_data,
    const ui::AXTreeData& new_data) {
  if (model_.is_readability_next_distillation_method()) {
    return;
  }
  VLOG(1) << "Tree data changed for tree ID: " << tree->GetAXTreeID()
          << "\n---- OLD DATA: " << old_data.tree_id << ": "
          << old_data.ToString() << "\n---- NEW DATA: " << new_data.tree_id
          << ": " << new_data.ToString();
  // If we are waiting for the tree id of the active tree to be populated,
  // distill once we have it.
  if (waiting_for_tree_id_ && old_data.tree_id == ui::AXTreeIDUnknown() &&
      new_data.tree_id != ui::AXTreeIDUnknown() &&
      model_.active_tree_id() == tree->GetAXTreeID()) {
    VLOG(1) << "OnTreeDataChanged populated the active tree ID: "
            << new_data.tree_id;
    Distill();
  }
}

void ReadAnythingAppController::OnStringAttributeChanged(
    ui::AXTree* tree,
    ui::AXNode* node,
    ax::mojom::StringAttribute attr,
    const std::string& old_value,
    const std::string& new_value) {
  if (attr != ax::mojom::StringAttribute::kUrl) {
    return;
  }

  // Also return early for Readability, since images for Readability are
  // processed separately.
  bool is_readability_distillation =
      model_.is_readability_next_distillation_method() ||
      model_.is_readability_current_distillation_method();
  if (is_readability_distillation) {
    return;
  }

  ui::AXNode* rm_node = model_.GetAXNode(node->id());
  if (!rm_node) {
    return;
  }
  // When the src for an image changes (e.g if an image was lazy loaded and
  // previously had a placeholder image), request the updated image. The info
  // will be returned via OnImageDataDownloaded.
  if (rm_node->GetRole() == ax::mojom::Role::kImage) {
    RequestImageData(node->id());
  }
}

bool ReadAnythingAppController::IsUpdateProcessingPaused(
    bool allow_selection_updates) const {
  if (model_.screen2x_distiller_running() ||
      read_aloud_model_.speech_playing()) {
    return true;
  }

  // Don't trigger distillation if reading mode isn't shown.
  if (!model_.is_shown()) {
    return true;
  }

  // Update processing should also be considered paused when Readability
  // is in the process of distilling the page.
  if (model_.is_readability_next_distillation_method() &&
      model_.distillation_state() ==
          read_anything::mojom::ReadAnythingDistillationState::
              kDistillationInProgress) {
    return true;
  }

  if (model_.active_presentation_state() ==
      read_anything::mojom::ReadAnythingPresentationState::
          kInImmersiveOverlay) {
    // We only want to block the processing/distillation pipeline if there is
    // already a good distillation on IRM. If a distillation or selection is
    // pending, or if the current distillation is empty, we don't want to
    // block the pending update.
    // TODO(b/574644874): Align Readability's pending selection handling with
    // Screen2x.
    if (allow_selection_updates && (model_.has_pending_selection() ||
                                    model_.requires_post_process_selection())) {
      return false;
    }

    return model_.distillation_state() ==
           read_anything::mojom::ReadAnythingDistillationState::
               kDistillationWithContent;
  }

  return false;
}

void ReadAnythingAppController::ProcessPendingUpdatesIfAllowed(
    bool allow_selection_updates) {
  if (IsUpdateProcessingPaused(allow_selection_updates) ||
      !model_.ContainsActiveTree()) {
    return;
  }

  if (!model_.UnserializePendingUpdates(model_.active_tree_id())) {
    return;
  }
  ProcessModelUpdates();
}

void ReadAnythingAppController::AccessibilityEventReceived(
    const ui::AXTreeID& tree_id,
    const std::vector<ui::AXTreeUpdate>& updates,
    const std::vector<ui::AXEvent>& events) {
  model_.PrepareForAXTreeUpdates(tree_id);
  // We need to keep the accessibility tree in sync with the page content
  // for Readability features like text selection and links.
  if (model_.should_apply_accessibility_updates_for_readability()) {
    ApplyAccessibilityUpdatesForReadability(tree_id, updates, events);
  } else {
    // Remove the const-ness of the data here so that subsequent methods can
    // move the data.
    if (tree_id == model_.active_tree_id() && IsUpdateProcessingPaused()) {
      VLOG(1)
          << "In AccessibilityEventReceived. Calling QueueAccessibilityUpdates "
             "because distiller should not run yet.";

      // PDF content can arrive while an earlier distillation is running.
      // Extend the debounce so that distillation's result isn't drawn before
      // these updates are processed. Scroll updates may also reset the timer
      // while distillation is in-flight, but won't re-trigger distillation once
      // it finishes.
      if (IsPdf() && model_.screen2x_distiller_running()) {
        pdf_draw_debouncer_->Reset();
      }

      model_.QueueAccessibilityUpdates(
          tree_id, const_cast<std::vector<ui::AXTreeUpdate>&>(updates),
          const_cast<std::vector<ui::AXEvent>&>(events));
      // The queued updates are applied only once update processing resumes
      // (e.g. once Reading Mode is shown), so the time until the tree is
      // ready would include that wait. Don't record it, unless the tree was
      // already ready and measured before these updates.
      if (!ax_tree_ready_for_current_active_tree_measured_) {
        ax_tree_ready_for_current_active_tree_recorded_ = true;
      }
    } else {
      model_.ApplyAccessibilityUpdates(
          tree_id, const_cast<std::vector<ui::AXTreeUpdate>&>(updates),
          const_cast<std::vector<ui::AXEvent>&>(events));
    }
  }

  MaybeLogAXTreeReady();

  // From this point onward, `updates` and `events` should not be accessed.
  if (tree_id != model_.active_tree_id() || IsUpdateProcessingPaused()) {
    return;
  }

  ProcessModelUpdates();
}

void ReadAnythingAppController::ProcessModelUpdates() {
  if (model_.is_readability_next_distillation_method()) {
    DCHECK(!model_.requires_distillation())
        << "Readability should not trigger Screen2x distillation.";
    DCHECK(!model_.redraw_required())
        << "Readability should not trigger a re-draw.";
    DCHECK(!model_.reset_draw_timer())
        << "Readability should not reset the draw timer.";
    DCHECK(!model_.reset_distillation_delay_timer())
        << "Readability should not reset the distillation delay timer.";
  }

  // If a subtree was created in a PDF, this value will be true and it will
  // reset the timer to distill. Reset before Distill(), which may call
  // OnAXTreeDistilled() synchronously.
  if (model_.reset_distillation_delay_timer()) {
    pdf_draw_debouncer_->Reset();
    model_.set_reset_distillation_delay_timer(false);
  }

  if (model_.requires_distillation()) {
    Distill();
  }

  if (IsReadabilityEnabled() &&
      model_.is_readability_next_distillation_method() &&
      model_.requires_readability_distillation()) {
    // Readability distillation is triggered immediately when the active tree
    // changes. Subsequent page events like kLoadComplete also
    // request distillation (primarily to handle same-document or SPA
    // navigations where the active AXTree ID remains the same).
    //
    // Check if the distillation request can be safely filtered out to avoid
    // re-distilling a page that has already successfully loaded.
    model_.ResetDistillationCompleteIfNeeded();
    if (model_.readability_distillation_complete_for_current_tree()) {
      // Clear the distillation flag as no further distillation is needed.
      model_.set_requires_readability_distillation(false);
    } else {
      PrepareForNewContentDistillation();
      if (features::IsReadAnythingDistillerRefactorEnabled()) {
        SetDistillationState(
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationInProgress);
        DistillationRequest request;
        request.reason = ReadabilityDistillationReason::kRedistill;
        ExecuteDistillation(request);
      } else {
        // In the legacy path, distillation results are sent via UpdateContent()
        // rather than this callback, so the callback does not need to be
        // handled.
        page_handler_->RequestReadabilityDistillation(
            ReadabilityDistillationReason::kRedistill, base::DoNothing());
      }
    }
  }

  if (model_.redraw_required()) {
    model_.reset_redraw_required();
    Draw(/* recompute_display_nodes= */ true);
  }

  // TODO(accessibility): it isn't clear this handles the pending updates path
  // correctly within the model.
  if (model_.requires_post_process_selection() &&
      !pdf_draw_debouncer_->IsRunning() &&
      !(IsPdf() && model_.screen2x_distiller_running())) {
    PostProcessSelection();
  }

  // If the user typed something, this value will be true and it will reset the
  // timer to distill.
  if (model_.reset_draw_timer()) {
    post_user_entry_draw_timer_->Reset();
    model_.set_reset_draw_timer(false);
  }
}

void ReadAnythingAppController::ExecuteJavaScript(const std::string& script) {
  if (!render_frame()) {
    return;
  }
  // TODO(crbug.com/40802192): Use v8::Function rather than javascript. If
  // possible, replace this function call with firing an event.
  render_frame()->ExecuteJavaScript(base::ASCIIToUTF16(script));
}

void ReadAnythingAppController::SetDistillationState(
    read_anything::mojom::ReadAnythingDistillationState state) {
  if (model_.distillation_state() == state) {
    return;
  }

  page_handler_->OnDistillationStateChanged(state);
  model_.set_distillation_state(state);
  if (state == read_anything::mojom::ReadAnythingDistillationState::
                   kDistillationWithContent) {
    // TODO(crbug.com/580978096): This can start while Reading Mode is hidden
    // (e.g. for Readability content), so PageDuration can include hidden time.
    model_.set_page_start_time(base::TimeTicks::Now());
  }
}

void ReadAnythingAppController::OnActiveAXTreeIDChanged(
    const ui::AXTreeID& tree_id,
    ukm::SourceId ukm_source_id,
    bool is_pdf) {
  if (tree_id == model_.active_tree_id() && !is_pdf) {
    VLOG(1) << "On active tree changed with same id: " << tree_id;
    return;
  }
  VLOG(1) << "On active tree changed with new id: " << tree_id;

  // The browser cancels a pending PDF translation when the page changes (see
  // ContentTranslateDriver::DidFinishNavigation()), so stop waiting for it.
  // Usually reading mode is closed then, which also stops waiting, but don't
  // rely on that to avoid keeping the new page behind the loading screen.
  if (ukm_source_id != ukm::kInvalidSourceId) {
    const ukm::SourceId previous_page_ukm_source_id =
        model_.active_page_ukm_source_id();
    if (previous_page_ukm_source_id != ukm::kInvalidSourceId &&
        ukm_source_id != previous_page_ukm_source_id) {
      SetTranslationState(ReadAnythingAppModel::TranslationState::kNone);
    }
    model_.set_active_page_ukm_source_id(ukm_source_id);
  }

  ax_tree_ready_for_current_active_tree_measured_ = false;
  ax_tree_ready_for_current_active_tree_recorded_ = false;
  active_tree_changed_start_time_ = base::TimeTicks::Now();
  waiting_for_tree_id_ = false;

  // If the previous tree was not unknown (e.g. this is not the first tree
  // seen), log session metrics for the previous tree.
  if (model_.active_tree_id() != ui::AXTreeIDUnknown()) {
    RecordSessionMetricsIfShown();
    // If Line Focus is still active, start a new session so subsequent
    // interactions continue to be tracked.
    if (IsLineFocusOn() && model_.is_shown()) {
      StartLineFocusSession();
    }
  }

  PrepareForNewContentDistillation();

  // Cancel any running draw timers.
  post_user_entry_draw_timer_->Stop();
  pdf_draw_debouncer_->Stop();
  // Also cancel a pending redraw after the user typed, which waits for Reading
  // Mode to be shown.
  model_.set_reset_draw_timer(false);

  model_.SetRootTreeId(tree_id);
  // The tree's updates can arrive before it becomes active (e.g. on a
  // navigation), so it can already be ready. Then there's no time from this
  // change to measure.
  if (model_.GetValidActiveTree()) {
    ax_tree_ready_for_current_active_tree_recorded_ = true;
  }
  model_.SetUkmSourceIdForTree(tree_id, ukm_source_id);
  model_.SetIsPdf(is_pdf);
  // Reset the PDF draw timer (even if RM is hidden). The debouncer will check
  // the state of RM at that point again and only act if it's still relevant.
  if (is_pdf) {
    pdf_draw_debouncer_->Reset();
  }

  if (read_aloud_model_.speech_playing()) {
    model_.SetUrlInformationCallback(
        base::BindOnce(&ReadAnythingAppController::OnUrlInformationSet,
                       weak_ptr_factory_.GetWeakPtr()));
  }

  // Delete all pending updates on the formerly active AXTree.
  // TODO(crbug.com/40802192): If distillation is in progress, cancel the
  // distillation request.
  model_.ClearPendingUpdates();
  model_.set_requires_distillation(false);
  model_.set_page_finished_loading(false);
  model_.set_page_start_time(std::nullopt);
  has_logged_distillation_status_ = false;

  // Reset the distillation method for the new page. Every navigation
  // starts with the flag-determined distillation method before potentially
  // falling back to Screen2x if needed. If the new page is a PDF, the
  // distillation method is set to Screen2x directly.
  // Also update `current_content_distillation_method` since showLoading will
  // clear the previous active distillation in case there's any.
  auto initial_method = GetInitialDistillationMethod();
  model_.set_next_distillation_method(initial_method);
  model_.set_current_content_distillation_method(initial_method);

  ExecuteJavaScript("chrome.readingMode.showLoading();");

  if (model_.is_readability_next_distillation_method()) {
    if (features::IsReadAnythingDistillerRefactorEnabled()) {
      SetDistillationState(read_anything::mojom::ReadAnythingDistillationState::
                               kDistillationInProgress);
      DistillationRequest request;
      request.reason = ReadabilityDistillationReason::kTreeChanged;
      ExecuteDistillation(request);
    }
    return;
  }
  DistillNewTree();
}

void ReadAnythingAppController::PrepareForNewContentDistillation() {
  if (!IsReadabilityEnabled()) {
    return;
  }
  rendered_text_blocks_ready_recorded_ = false;
  active_tree_changed_start_time_ = base::TimeTicks::Now();

  // TODO: crbug.com/526701545: Show Loading screen when re-distilling.

  model_.ResetReadabilityState();
  model_.set_readability_distillation_complete_for_current_tree(false);
  model_.set_has_logged_early_selection(false);
}

ReadAnythingAppModel::DistillationMethod
ReadAnythingAppController::GetInitialDistillationMethod() const {
  if (forced_distillation_method_for_testing_) {
    return *forced_distillation_method_for_testing_;
  }

  // If the current page is a PDF or a Google Doc, override
  // IsReadAnythingWithReadabilityEnabled flag and return kScreen2x.
  return IsPdf() || IsGoogleDocs() ||
                 !features::IsReadAnythingWithReadabilityEnabled()
             ? ReadAnythingAppModel::DistillationMethod::kScreen2x
             : ReadAnythingAppModel::DistillationMethod::kReadability;
}

void ReadAnythingAppController::DistillNewTree() {
  // After the active tree has changed, start a timer for logging distillation
  // success or failures. Logging this via a timer reduces duplicate
  // distillation / failures being logged. While Reading Mode is hidden,
  // Distill() or OnReadingModeShown() starts the timer once it's shown.
  distillations_completed_ = 0;
  distillation_attempts_ = 0;
  has_logged_distillation_status_ = false;
  distillation_status_logging_delay_timer_.Stop();
  if (model_.is_shown()) {
    MaybeStartDistillationStatusTimer();
  }

  SetDistillationState(read_anything::mojom::ReadAnythingDistillationState::
                           kDistillationInProgress);

  // When the UI first constructs, this function may be called before tree_id
  // has been added to the tree list in AccessibilityEventReceived. In that
  // case, do not distill.
  if (model_.active_tree_id() != ui::AXTreeIDUnknown() &&
      model_.ContainsActiveTree()) {
    Distill();
  }
}

void ReadAnythingAppController::MaybeStartDistillationStatusTimer() {
  if (has_logged_distillation_status_ ||
      distillation_status_logging_delay_timer_.IsRunning()) {
    return;
  }
  distillation_status_logging_delay_timer_.Start(
      FROM_HERE, base::Milliseconds(kDistillationLoggingDelayMs),
      base::BindOnce(
          &ReadAnythingAppController::RecordScreen2xDistillationStatus,
          base::Unretained(this)));
}

void ReadAnythingAppController::RecordScreen2xDistillationStatus() {
  // OnReadingModeHidden() and OnTabWillDetach() record a pending status before
  // they clear is_shown_ (see RecordSessionMetricsIfShown()), so this check
  // doesn't drop it.
  if (!model_.is_shown() || has_logged_distillation_status_) {
    return;
  }
  read_anything::mojom::DistillationStatus distillation_status;
  if (model_.distillation_in_progress()) {
    distillation_status =
        distillation_attempts_ > 1
            ? read_anything::mojom::DistillationStatus::kRestarted
            : read_anything::mojom::DistillationStatus::kStillRunning;
  } else if (!model_.display_node_ids().empty()) {
    // TODO(b/525047429): Ensure that a kSuccess isn't logged if there are
    // display nodes with no text.
    distillation_status = read_anything::mojom::DistillationStatus::kSuccess;
  } else {
    distillation_status = read_anything::mojom::DistillationStatus::kFailure;
  }

  RecordDistillationStatus(distillation_status);
  distillations_completed_ = 0;
}

void ReadAnythingAppController::RecordDistillationStatus(
    read_anything::mojom::DistillationStatus status) {
  if (has_logged_distillation_status_) {
    // If reading mode is reopened on the same page and distillation isn't
    // retriggered, don't log distillation status again.
    return;
  }
  page_handler_->OnDistillationStatus(status, model_.words_distilled());
  ukm::builders::Accessibility_ReadAnything_Distillation(
      model_.GetUkmSourceId())
      .SetDistillationStatus(static_cast<int>(status))
      .Record(ukm_recorder_.get());
  has_logged_distillation_status_ = true;
}

void ReadAnythingAppController::RecordNumSelections() {
  ukm::builders::Accessibility_ReadAnything_EmptyState(model_.GetUkmSourceId())
      .SetTotalNumSelections(model_.GetNumSelections())
      .Record(ukm_recorder_.get());
  model_.SetNumSelections(0);
}

void ReadAnythingAppController::RecordEstimatedWordsSeen() {
  VLOG(1) << "Words seen: " << model_.words_seen();
  base::UmaHistogramCustomCounts(kWordsSeenHistogramName, model_.words_seen(),
                                 1, kMaxWordsConsumed, kWordsConsumedBuckets);
  model_.set_words_seen(0);
}

void ReadAnythingAppController::RecordEstimatedWordsHeard() {
  VLOG(1) << "Words heard: " << model_.words_heard();
  base::UmaHistogramCustomCounts(kWordsHeardHistogramName, model_.words_heard(),
                                 1, kMaxWordsConsumed, kWordsConsumedBuckets);
  model_.set_words_heard(0);
}

// TODO(crbug.com/525868787): Incorporate OnAXTreeReady for getting the
// processed AXTree after it is processed.
void ReadAnythingAppController::MaybeLogAXTreeReady() {
  if (ax_tree_ready_for_current_active_tree_recorded_) {
    return;
  }

  if (model_.GetValidActiveTree()) {
    if (!ax_tree_ready_for_current_active_tree_measured_) {
      elapsed_time_ax_tree_ready_ =
          base::TimeTicks::Now() - active_tree_changed_start_time_;
      ax_tree_ready_for_current_active_tree_measured_ = true;
    }

    // Defer recording until Reading Mode is shown.
    if (model_.is_shown() && ax_tree_ready_for_current_active_tree_measured_) {
      base::UmaHistogramLongTimes(
          "Accessibility.ReadAnything."
          "TimeFromActiveAXTreeIDChangedToAXTreeReady2",
          elapsed_time_ax_tree_ready_);
      ax_tree_ready_for_current_active_tree_recorded_ = true;
    }
  }
}

void ReadAnythingAppController::OnAXTreeDestroyed(const ui::AXTreeID& tree_id) {
  // Cancel any running draw timers.
  VLOG(1) << "OnAXTreeDestroyed: " << tree_id;
  post_user_entry_draw_timer_->Stop();
  model_.OnAXTreeDestroyed(tree_id);
}

void ReadAnythingAppController::UpdateActiveDistiller() {
  CHECK(distiller_factory_);
  ReadAnythingAppModel::DistillationMethod method =
      model_.next_distillation_method();
  if (active_distiller_ &&
      active_distiller_->GetDistillationMethod() == method) {
    return;
  }
  // Replacing a Screen2x distiller drops its pending result, so
  // OnAXTreeDistilled() never clears screen2x_distiller_running_. Clear it
  // here, or update processing stays paused for the rest of the WebUI's
  // lifetime.
  // TODO(crbug.com/587049657): Remove this once ReadAnythingDistiller owns
  // in-flight state and resets via IsDistillationInProgress() and Reset().
  if (active_distiller_ &&
      active_distiller_->GetDistillationMethod() ==
          ReadAnythingAppModel::DistillationMethod::kScreen2x) {
    model_.set_screen2x_distiller_running(false);
  }
  // Recreating active_distiller_ destructs the previous instance,
  // canceling its in-flight operations and dropping pending callbacks.
  active_distiller_ = distiller_factory_->CreateDistiller(
      method,
      base::BindRepeating(&ReadAnythingAppController::OnDistillationComplete,
                          weak_ptr_factory_.GetWeakPtr()));
}

void ReadAnythingAppController::ExecuteDistillation(
    const DistillationRequest& request) {
  // Ensure the active distiller matches the model's next distillation method
  // before dispatching the request.
  UpdateActiveDistiller();
  CHECK(active_distiller_);
  active_distiller_->Distill(request);
}

void ReadAnythingAppController::Distill() {
  if (IsUpdateProcessingPaused()) {
    // When distillation is in progress, the model may have queued up tree
    // updates. In those cases, assume we eventually get to `OnAXTreeDistilled`,
    // where we re-request `Distill`. When speech is playing, assume it will
    // eventually stop and call `OnIsSpeechActiveChanged` where we
    // re-request `Distill`.
    model_.set_requires_distillation(true);
    return;
  }

  model_.set_requires_distillation(false);

  ui::AXSerializableTree* tree = model_.GetActiveTree();
  if (tree->GetAXTreeID() == ui::AXTreeIDUnknown()) {
    VLOG(1)
        << "Active tree's ID has not been populated yet, skipping distillation";
    waiting_for_tree_id_ = true;
    return;
  }
  if (!tree->root()) {
    return;
  }

  if (model_.requires_tree_lang()) {
    model_.set_requires_tree_lang(false);
    std::string tree_lang = tree->root()->GetLanguage();
    SetLanguageCode(tree_lang.empty()
                        ? read_aloud_model_.default_language_code()
                        : tree_lang);
  }

  distillation_attempts_++;
  model_.set_screen2x_distiller_running(true);
  SetDistillationState(read_anything::mojom::ReadAnythingDistillationState::
                           kDistillationInProgress);
  VLOG(1) << "Distilling tree with ID: " << tree->GetAXTreeID();

  if (features::IsReadAnythingDistillerRefactorEnabled()) {
    DistillationRequest request;
    request.tree = tree;
    request.ukm_source_id = model_.GetUkmSourceId();
    ExecuteDistillation(request);
  } else {
    std::unique_ptr<
        ui::AXTreeSource<const ui::AXNode*, ui::AXTreeData*, ui::AXNodeData>>
        tree_source(tree->CreateTreeSource());
    ui::AXTreeSerializer<const ui::AXNode*, std::vector<const ui::AXNode*>,
                         ui::AXTreeUpdate*, ui::AXTreeData*, ui::AXNodeData>
        serializer(tree_source.get());
    ui::AXTreeUpdate snapshot;
    CHECK(serializer.SerializeChanges(tree->root(), &snapshot));
    distiller_->Distill(*tree, snapshot, model_.GetUkmSourceId());
  }

  MaybeStartDistillationStatusTimer();
}

void ReadAnythingAppController::RequestReadabilityDistillation(
    ReadabilityDistillationReason reason,
    read_anything::mojom::UntrustedPageHandler::
        RequestReadabilityDistillationCallback callback) {
  page_handler_->RequestReadabilityDistillation(reason, std::move(callback));
}

void ReadAnythingAppController::OnDistillationComplete(
    const DistillationResult& result) {
  CHECK(features::IsReadAnythingDistillerRefactorEnabled());
  switch (result.type) {
    case DistillationResult::Type::kAXNodeIds:
      OnAXTreeDistilled(result.tree_id, result.node_ids);
      break;
    case DistillationResult::Type::kHTML:
      // TODO(b/543987370): Rename once the mojo UpdateContent() is removed.
      UpdateContent(result.title, result.html_content);
      break;
  }
}

void ReadAnythingAppController::OnAXTreeDistilled(
    const ui::AXTreeID& tree_id,
    const std::vector<ui::AXNodeID>& content_node_ids) {
  // The distiller will call OnAXTreeDistilled when the main content extractor
  // disconnects. If this happens during middle of a distillation, there was an
  // error, and we should reset the model. However, this disconnect can also
  // happen after a long time of inactivity. In this case, we shouldn't reset
  // the model since the last state is still the correct state and clearing the
  // model causes issues for read aloud.
  if (!model_.screen2x_distiller_running() &&
      tree_id == ui::AXTreeIDUnknown() && content_node_ids.empty()) {
    VLOG(1) << "Distillation terminated after the main content extractor "
               "disconnected";
    return;
  }

  // Reset distillation in progress, because distillation just finished. This
  // is needed for the IsUpdateProcessingPaused check below, because it will
  // consider the processing pipeline paused if distillation is in progress.
  model_.set_screen2x_distiller_running(false);

  // If speech is playing, we don't want to redraw and disrupt speech. We will
  // re-distill once speech pauses.
  if (IsUpdateProcessingPaused()) {
    model_.set_requires_distillation(true);
    VLOG(1) << "Distillation terminated because update processing is paused";
    return;
  }
  // Return early if any of the following scenarios occurred while waiting for
  // distillation to complete:
  // 1. tree_id != model_.active_tree_id(): The active tree was changed.
  // 2. model_.active_tree_id()== ui::AXTreeIDUnknown(): The active tree was
  // change to
  //    an unknown tree id.
  // 3. !model_.ContainsTree(tree_id): The distilled tree was destroyed.
  // 4. tree_id == ui::AXTreeIDUnknown(): The distiller sent back an unknown
  //    tree id which occurs when there was an error.
  if (tree_id != model_.active_tree_id() ||
      model_.active_tree_id() == ui::AXTreeIDUnknown() ||
      !model_.ContainsTree(tree_id) || tree_id == ui::AXTreeIDUnknown()) {
    // VLOG statements added to help with debugging issues with distillation
    // on non-dev builds.
    if (tree_id != model_.active_tree_id()) {
      VLOG(1) << "Distillation terminated because not on active tree";
    }
    if (model_.active_tree_id() == ui::AXTreeIDUnknown()) {
      VLOG(1) << "Distillation terminated because active tree is unknown";
    }
    if (!model_.ContainsTree(tree_id)) {
      VLOG(1) << "Distillation terminated because current tree is missing";
    }
    if (tree_id == ui::AXTreeIDUnknown()) {
      VLOG(1) << "Distillation terminated because current tree is unknown";
    }
    return;
  }

  // Reset state, including the current side panel selection so we can update
  // it based on the new main panel selection in PostProcessSelection below.
  model_.Reset(content_node_ids);

  if (!model_.content_node_ids().empty()) {
    // If there are content_node_ids, this means the AXTree was successfully
    // distilled. We must call this before PostProcessSelection() below because
    // that call checks if the current selection is inside the currently
    // displayed nodes. Thus, we have to calculate the display nodes first.
    if (!pdf_draw_debouncer_->IsRunning()) {
      model_.ComputeDisplayNodeIdsForDistilledTree();
    }

    distillations_completed_++;
  }

  // If there's no distillable content on the active tree, allow child tree
  // content to be distilled. This is needed to distill content on pages with a
  // single root node containing an iframe that contains a tree with all the
  // page's content.
  model_.AllowChildTreeForActiveTree(model_.content_node_ids().empty());

  // Draw the selection in the side panel (if one exists in the main panel).
  if (!pdf_draw_debouncer_->IsRunning() && !PostProcessSelection()) {
    // If a draw did not occur, make sure to draw. This will happen if there is
    // no main content selection when the tree is distilled. Sometimes in Gmail,
    // The above call to ComputeDisplayNodeIdsForDistilledTree still produces
    // an empty display node list. If that happens and there are content nodes,
    // we should recompute the display nodes again.
    bool should_recompute_display_nodes =
        !model_.content_node_ids().empty() &&
        model_.GetCurrentlyVisibleNodes()->empty();
    VLOG(1) << "In OnAXTreeDistilled content node size: "
            << model_.content_node_ids().size()
            << " and display node size: " << model_.display_node_ids().size()
            << " and selection node size: "
            << model_.selection_node_ids().size();
    Draw(should_recompute_display_nodes);

    // Call DrawSelection again after Draw to ensure selection is not lost
    // when DOM is recreated by Draw.
    if (model_.unprocessed_selections_from_reading_mode() == 0) {
      DrawSelection();
    }
  }

  // AXNode's language code is BCP 47. Only the base language is needed to
  // record the metric.
  std::string language = model_.GetActiveTree()->root()->GetLanguage();
  if (!language.empty()) {
    base::UmaHistogramSparse(
        "Accessibility.ReadAnything.Language",
        base::HashMetricName(language::ExtractBaseLanguage(language)));
  }

  if (IsPdf()) {
    // PDF pages can still be queued when a distillation finishes. Process them
    // before kDistillationWithContent pauses update processing in immersive
    // mode, so the remaining pages and their selection aren't dropped.
    ProcessPendingUpdatesIfAllowed();
  }

  // Don't override the in-progress state if processing pending updates started
  // a new distillation; its OnAXTreeDistilled() will set the final state.
  if (!model_.screen2x_distiller_running()) {
    if (model_.is_empty()) {
      // For Google Docs and PDFs, the initial AXTree may be empty while the
      // document is loading. Therefore, to avoid displaying an empty side
      // panel, wait for the page to finish loading.
      if (!pdf_draw_debouncer_->IsRunning() &&
          (!IsGoogleDocs() || model_.page_finished_loading())) {
        SetDistillationState(
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationEmpty);
        DrawEmptyState();
      }
    } else if (!IsPdf() || (!pdf_draw_debouncer_->IsRunning() &&
                            ShouldReportPdfContent())) {
      // A PDF's content is drawn as its pages are distilled, but may only be
      // reported once the whole PDF is loaded. See ShouldReportPdfContent().
      SetDistillationState(read_anything::mojom::ReadAnythingDistillationState::
                               kDistillationWithContent);
    }
  }

  if (model_.is_readability_next_distillation_method() || IsPdf()) {
    return;
  }
  // Once drawing is complete, process pending updates on the active tree if
  // there are no other factors blocking the processing of updates.
  ProcessPendingUpdatesIfAllowed();
}

void ReadAnythingAppController::OnPdfDebounceFinished() {
  if (!model_.is_shown()) {
    // The debouncer only runs for PDFs, which always use Screen2x. Nothing has
    // been drawn for the settled PDF, so if it has a tree and no distillation
    // is in flight (one in flight marks the tree when it finishes), mark the
    // tree for distillation. Then OnReadingModeShown() distills it instead of
    // leaving stale kDistillationInProgress state.
    if (model_.ContainsActiveTree() && !model_.screen2x_distiller_running() &&
        model_.distillation_state() ==
            read_anything::mojom::ReadAnythingDistillationState::
                kDistillationInProgress) {
      model_.set_requires_distillation(true);
    }
    return;
  }

  // Let OnAXTreeDistilled() draw the in-flight distillation's result rather
  // than drawing the stale, possibly empty, model.
  if (model_.screen2x_distiller_running()) {
    return;
  }

  // OnAXTreeDistilled() defers this work while the debouncer runs. Compute
  // display nodes first since PostProcessSelection() checks against them.
  if (!model_.content_node_ids().empty()) {
    model_.ComputeDisplayNodeIdsForDistilledTree();
  }

  // The debouncer starts when the PDF becomes the active tree, so it can fire
  // before any updates for that tree arrive. PostProcessSelection() requires
  // the active tree to exist.
  if (!model_.ContainsActiveTree() || !PostProcessSelection()) {
    if (model_.is_empty()) {
      DrawEmptyState();
    } else {
      bool should_recompute_display_nodes =
          !model_.content_node_ids().empty() &&
          model_.GetCurrentlyVisibleNodes()->empty();
      Draw(should_recompute_display_nodes);
      if (model_.unprocessed_selections_from_reading_mode() == 0) {
        DrawSelection();
      }
    }
  }

  if (model_.is_empty()) {
    SetDistillationState(
        read_anything::mojom::ReadAnythingDistillationState::kDistillationEmpty);
  } else if (ShouldReportPdfContent()) {
    SetDistillationState(read_anything::mojom::ReadAnythingDistillationState::
                             kDistillationWithContent);
  }
}

bool ReadAnythingAppController::ShouldReportPdfContent() const {
  // TODO(crbug.com/467180032): Wait for the whole PDF to load for all PDFs in
  // Reading Mode, and set the page start time when the content is first drawn
  // rather than when it's reported.
  if (!IsTranslatePdfEnabled()) {
    return true;
  }
  // Only report the content once the whole PDF is loaded into its accessibility
  // tree, since more of it is distilled and drawn as it loads. E.g. a pending
  // translation is triggered once the content is reported, and only the content
  // drawn by then is translated. This also keeps immersive mode processing
  // updates until the PDF is loaded.
  return model_.IsPdfFullyLoaded();
}

bool ReadAnythingAppController::PostProcessSelection() {
  // It's possible for the active tree to be destroyed in-between when
  // OnAXTreeDistilled returns early if the model doesn't contain the active
  // tree and when PostProcessSelection is called after
  // ComputeDisplayNodeIdsForDistilledTree is called. This seems to happen
  // when it takes a long time to compute the display nodes. If this happens,
  // return false rather than trying to continue to process information on a
  // destroyed tree.
  DUMP_WILL_BE_CHECK(model_.ContainsActiveTree());
  if (!model_.ContainsActiveTree()) {
    return false;
  }

  // Don't process the selection while reading mode is hidden, since the side
  // panel can't be redrawn. The selection stays pending until reading mode is
  // shown.
  if (!model_.is_shown()) {
    return false;
  }

  bool did_draw = false;
  // Note post `model_.PostProcessSelection` returns true if a draw is required.
  if (model_.PostProcessSelection()) {
    did_draw = true;
    // A selection made on the page replaces the translation failure message,
    // so that the selected content is shown.
    if (model_.has_selection() &&
        model_.unprocessed_selections_from_reading_mode() == 0 &&
        model_.translation_state() ==
            ReadAnythingAppModel::TranslationState::kFailed) {
      SetTranslationState(ReadAnythingAppModel::TranslationState::kNone);
    }
    if (model_.is_empty()) {
      DrawEmptyState();
    } else if (model_.is_readability_next_distillation_method()) {
      if (IsInSelectionMode()) {
        Draw(/*recompute_display_nodes=*/false);
      } else {
        DrawReadabilityContent();
      }
    } else {
      bool should_recompute_display_nodes = !model_.content_node_ids().empty();
      VLOG(1) << "In PostProcessSelection content node size: "
              << model_.content_node_ids().size()
              << " and display node size: " << model_.display_node_ids().size()
              << " and selection node size: "
              << model_.selection_node_ids().size();
      Draw(should_recompute_display_nodes);
    }
  }
  // Skip drawing the selection in the side panel if the selection originally
  // came from there.
  if (model_.unprocessed_selections_from_reading_mode() == 0) {
    DrawSelection();
  } else {
    model_.decrement_selections_from_reading_mode();
  }
  return did_draw;
}

void ReadAnythingAppController::Draw(bool recompute_display_nodes) {
  // On pages distilled via Readability, `Draw()` is only used when rendering a
  // user selection. Main article content is drawn via
  // `DrawReadabilityContent()` instead.
  DCHECK(!model_.is_readability_next_distillation_method() ||
         IsInSelectionMode())
      << "Draw called for Readability outside of selection mode.";

  // For Google Docs, do not show any text before the doc finishing loading.
  if (pdf_draw_debouncer_->IsRunning() ||
      (IsGoogleDocs() && !model_.page_finished_loading())) {
    return;
  }

  // TODO: crbug.com/463940276- Long-term, we should ensure that Draw is
  // not being called at all when reading mode is hidden.
  // Don't attempt to draw if reading mode is hidden.
  if (!model_.is_shown()) {
    return;
  }

  if (recompute_display_nodes && !model_.content_node_ids().empty()) {
    model_.ComputeDisplayNodeIdsForDistilledTree();
  } else {
    VLOG(1) << "Not recomputing display nodes, content node size: "
            << model_.content_node_ids().size();
  }

  // Update the current distillation method to Screen2x now that the content is
  // about to be drawn.
  model_.set_current_content_distillation_method(
      ReadAnythingAppModel::DistillationMethod::kScreen2x);

  // This call should check that the active tree isn't in an undistilled state
  // -- that is, it is awaiting distillation or never requested distillation.
  ExecuteJavaScript("chrome.readingMode.updateContent();");
}

void ReadAnythingAppController::OnPostUserEntryDrawTimerFired() {
  // The user can switch away before this redraw is due. Then restart its
  // delay once Reading Mode is shown again, as when the user types while
  // it's hidden (see ProcessModelUpdates()).
  if (!model_.is_shown()) {
    model_.set_reset_draw_timer(true);
    return;
  }
  Draw(/*recompute_display_nodes=*/true);
}

void ReadAnythingAppController::DrawSelection() {
  // This call should check that the active tree isn't in an undistilled state
  // -- that is, it is awaiting distillation or never requested distillation.
  ExecuteJavaScript("chrome.readingMode.updateSelection();");
}

void ReadAnythingAppController::DrawEmptyState() {
  // On pages distilled via Readability, `DrawEmptyState()` is only used when in
  // selection mode.
  DCHECK(!model_.is_readability_next_distillation_method() ||
         IsInSelectionMode())
      << "DrawEmptyState called for Readability outside of selection mode.";

  // Update the current distillation method to Screen2x now that the content is
  // about to be drawn.
  model_.set_current_content_distillation_method(
      ReadAnythingAppModel::DistillationMethod::kScreen2x);

  ExecuteJavaScript("chrome.readingMode.showEmpty();");
}

void ReadAnythingAppController::DrawReadabilityContent() {
  model_.set_current_content_distillation_method(
      ReadAnythingAppModel::DistillationMethod::kReadability);

  // Reset text blocks and the old mapping when content is updated, and reset
  // should map flag to not trigger a false positive when rendered text is not
  // ready.
  model_.set_readability_text_blocks({});
  model_.SetTextToAXMap({});
  model_.set_should_map_rendered_text_to_tree_for_readability(false);
  model_.set_is_readability_mapping_in_progress(true);
  ExecuteJavaScript("chrome.readingMode.updateContent();");

  // Update anchors.
  model_.set_should_extract_anchors_from_tree_for_readability(true);
  bool didProcessAnchors = model_.ProcessAXTreeAnchors();
  if (didProcessAnchors) {
    ExecuteJavaScript("chrome.readingMode.onAnchorsReadyForReadability();");
  }
}

void ReadAnythingAppController::LogEmptyState() {
  if (!model_.is_shown()) {
    return;
  }
  base::UmaHistogramEnumeration(ReadAnythingAppModel::kEmptyStateHistogramName,
                                ReadAnythingAppModel::EmptyState::kShown);
}

void ReadAnythingAppController::OnSettingsRestoredFromPrefs(
    read_anything::mojom::LineSpacing line_spacing,
    read_anything::mojom::LetterSpacing letter_spacing,
    const std::string& font,
    double font_size,
    bool links_enabled,
    bool images_enabled,
    read_anything::mojom::Colors color,
    double speech_rate,
    base::DictValue voices,
    base::ListValue languages_enabled_in_pref,
    read_anything::mojom::HighlightGranularity granularity,
    read_anything::mojom::LineFocus last_non_disabled_line_focus,
    bool line_focus_enabled) {
  read_aloud_model_.OnSettingsRestoredFromPrefs(
      speech_rate, &languages_enabled_in_pref, &voices, granularity);
  bool needs_redraw_for_links = model_.links_enabled() != links_enabled;
  model_.OnSettingsRestoredFromPrefs(
      line_spacing, letter_spacing, font, font_size, links_enabled,
      images_enabled, color, last_non_disabled_line_focus, line_focus_enabled);
  ExecuteJavaScript("chrome.readingMode.restoreSettingsFromPrefs();");
  // Only redraw if there is an active tree.
  if (needs_redraw_for_links &&
      model_.active_tree_id() != ui::AXTreeIDUnknown()) {
    ExecuteJavaScript("chrome.readingMode.updateLinks();");
  }
}

void ReadAnythingAppController::ScreenAIServiceReady() {
  model_.set_is_screen_ai_service_ready(true);
  if (!features::IsReadAnythingDistillerRefactorEnabled() && distiller_) {
    distiller_->ScreenAIServiceReady();
  }
}

void ReadAnythingAppController::TogglePinState() {
  page_handler_->TogglePinState();
}

const gin::WrapperInfo* ReadAnythingAppController::wrapper_info() const {
  return &kWrapperInfo;
}

gin::ObjectTemplateBuilder ReadAnythingAppController::GetObjectTemplateBuilder(
    v8::Isolate* isolate) {
  return gin::Wrappable<ReadAnythingAppController>::GetObjectTemplateBuilder(
             isolate)
      .SetProperty<&ReadAnythingAppController::RootId>("rootId")
      .SetProperty<&ReadAnythingAppController::StartNodeId>("startNodeId")
      .SetProperty<&ReadAnythingAppController::StartOffset>("startOffset")
      .SetProperty<&ReadAnythingAppController::EndNodeId>("endNodeId")
      .SetProperty<&ReadAnythingAppController::EndOffset>("endOffset")
      .SetProperty<&ReadAnythingAppController::HasValidSelection>(
          "hasValidSelection")
      .SetProperty<&ReadAnythingAppController::FontName>("fontName")
      .SetProperty<&ReadAnythingAppController::FontSize>("fontSize")
      .SetProperty<&ReadAnythingAppController::LinksEnabled>("linksEnabled")
      .SetProperty<&ReadAnythingAppController::ImagesEnabled>("imagesEnabled")
      .SetProperty<&ReadAnythingAppController::LetterSpacing>("letterSpacing")
      .SetProperty<&ReadAnythingAppController::LineSpacing>("lineSpacing")
      .SetProperty<&ReadAnythingAppController::StandardLineSpacing>(
          "standardLineSpacing")
      .SetProperty<&ReadAnythingAppController::LooseLineSpacing>(
          "looseLineSpacing")
      .SetProperty<&ReadAnythingAppController::VeryLooseLineSpacing>(
          "veryLooseLineSpacing")
      .SetProperty<&ReadAnythingAppController::StandardLetterSpacing>(
          "standardLetterSpacing")
      .SetProperty<&ReadAnythingAppController::WideLetterSpacing>(
          "wideLetterSpacing")
      .SetProperty<&ReadAnythingAppController::VeryWideLetterSpacing>(
          "veryWideLetterSpacing")
      .SetProperty<&ReadAnythingAppController::ColorTheme>("colorTheme")
      .SetProperty<&ReadAnythingAppController::HighlightGranularity>(
          "highlightGranularity")
      .SetProperty<&ReadAnythingAppController::LastNonDisabledLineFocus>(
          "lastNonDisabledLineFocus")
      .SetProperty<&ReadAnythingAppController::IsLineFocusOn>("isLineFocusOn")
      .SetProperty<&ReadAnythingAppController::DefaultTheme>("defaultTheme")
      .SetProperty<&ReadAnythingAppController::LightTheme>("lightTheme")
      .SetProperty<&ReadAnythingAppController::DarkTheme>("darkTheme")
      .SetProperty<&ReadAnythingAppController::YellowTheme>("yellowTheme")
      .SetProperty<&ReadAnythingAppController::BlueTheme>("blueTheme")
      .SetProperty<&ReadAnythingAppController::HighContrastTheme>(
          "highContrastTheme")
      .SetProperty<&ReadAnythingAppController::LowContrastLightTheme>(
          "lowContrastLightTheme")
      .SetProperty<&ReadAnythingAppController::LowContrastDarkTheme>(
          "lowContrastDarkTheme")
      .SetProperty<&ReadAnythingAppController::AutoHighlighting>(
          "autoHighlighting")
      .SetProperty<&ReadAnythingAppController::WordHighlighting>(
          "wordHighlighting")
      .SetProperty<&ReadAnythingAppController::PhraseHighlighting>(
          "phraseHighlighting")
      .SetProperty<&ReadAnythingAppController::SentenceHighlighting>(
          "sentenceHighlighting")
      .SetProperty<&ReadAnythingAppController::NoHighlighting>("noHighlighting")
      .SetProperty<&ReadAnythingAppController::PauseButtonStopSource>(
          "pauseButtonStopSource")
      .SetProperty<&ReadAnythingAppController::KeyboardShortcutStopSource>(
          "keyboardShortcutStopSource")
      .SetProperty<&ReadAnythingAppController::EngineInterruptStopSource>(
          "engineInterruptStopSource")
      .SetProperty<&ReadAnythingAppController::EngineErrorStopSource>(
          "engineErrorStopSource")
      .SetProperty<&ReadAnythingAppController::ContentFinishedStopSource>(
          "contentFinishedStopSource")
      .SetProperty<
          &ReadAnythingAppController::UnexpectedUpdateContentStopSource>(
          "unexpectedUpdateContentStopSource")
      .SetProperty<&ReadAnythingAppController::LineFocusOff>("lineFocusOff")
      .SetProperty<&ReadAnythingAppController::LineFocusSmallStaticWindow>(
          "lineFocusSmallStaticWindow")
      .SetProperty<&ReadAnythingAppController::LineFocusMediumStaticWindow>(
          "lineFocusMediumStaticWindow")
      .SetProperty<&ReadAnythingAppController::LineFocusLargeStaticWindow>(
          "lineFocusLargeStaticWindow")
      .SetProperty<&ReadAnythingAppController::LineFocusSmallCursorWindow>(
          "lineFocusSmallCursorWindow")
      .SetProperty<&ReadAnythingAppController::LineFocusMediumCursorWindow>(
          "lineFocusMediumCursorWindow")
      .SetProperty<&ReadAnythingAppController::LineFocusLargeCursorWindow>(
          "lineFocusLargeCursorWindow")
      .SetProperty<&ReadAnythingAppController::LineFocusStaticLine>(
          "lineFocusStaticLine")
      .SetProperty<&ReadAnythingAppController::LineFocusCursorLine>(
          "lineFocusCursorLine")
      .SetProperty<&ReadAnythingAppController::MaxLineWidth>("maxLineWidth")
      .SetProperty<&ReadAnythingAppController::ActivePresentationState>(
          "activePresentationState")
      .SetProperty<&ReadAnythingAppController::InHiddenPresentationState>(
          "inHiddenPresentationState")
      .SetProperty<&ReadAnythingAppController::InSidePanelPresentationState>(
          "inSidePanelPresentationState")
      .SetProperty<
          &ReadAnythingAppController::InImmersiveOverlayPresentationState>(
          "inImmersiveOverlayPresentationState")
      .SetProperty<&ReadAnythingAppController::SpeechRate>("speechRate")
      .SetProperty<&ReadAnythingAppController::IsGoogleDocs>("isGoogleDocs")
      .SetProperty<&ReadAnythingAppController::IsPdf>("isPdf")
      .SetProperty<&ReadAnythingAppController::IsContentTranslated>(
          "isContentTranslated")
      .SetProperty<&ReadAnythingAppController::GetTranslationState>(
          "translationState")
      .SetProperty<&ReadAnythingAppController::IsImprovedReadAloudEnabled>(
          "isImprovedReadAloudEnabled")
      .SetProperty<&ReadAnythingAppController::IsReadAnythingImprovedUiEnabled>(
          "isReadAnythingImprovedUiEnabled")
      .SetProperty<
          &ReadAnythingAppController::IsReadAnythingTranslateEntryPointEnabled>(
          "isReadAnythingTranslateEntryPointEnabled")
      .SetProperty<
          &ReadAnythingAppController::IsReadAnythingSendFeedbackEnabled>(
          "isReadAnythingSendFeedbackEnabled")
      .SetProperty<&ReadAnythingAppController::IsTranslatePdfEnabled>(
          "isTranslatePdfEnabled")
      .SetProperty<&ReadAnythingAppController::
                       IsReadAnythingReadAloudExperimentalPlaybackUiEnabled>(
          "isReadAnythingReadAloudExperimentalPlaybackUiEnabled")
      .SetProperty<&ReadAnythingAppController::IsReadabilityEnabled>(
          "isReadabilityEnabled")
      .SetProperty<&ReadAnythingAppController::GetDistillationMethod>(
          "activeDistillationMethod")
      .SetProperty<&ReadAnythingAppController::GetLanguageCodeForSpeech>(
          "baseLanguageForSpeech")
      .SetProperty<&ReadAnythingAppController::RequiresDistillation>(
          "requiresDistillation")
      .SetProperty<&ReadAnythingAppController::GetDefaultLanguageCodeForSpeech>(
          "defaultLanguageForSpeech")
      .SetProperty<&ReadAnythingAppController::IsPhraseHighlightingEnabled>(
          "isPhraseHighlightingEnabled")
      .SetProperty<&ReadAnythingAppController::GetReadabilityTitle>("htmlTitle")
      .SetProperty<&ReadAnythingAppController::GetDocumentUrl>("documentUrl")
      .SetProperty<&ReadAnythingAppController::GetReadabilityContentHtml>(
          "htmlContent")
      .SetProperty<&ReadAnythingAppController::GetReadabilityAnchors>(
          "axTreeAnchors")
      .SetProperty<&ReadAnythingAppController::DistillationTypeScreen2x>(
          "distillationTypeScreen2x")
      .SetProperty<&ReadAnythingAppController::DistillationTypeReadability>(
          "distillationTypeReadability")
      .SetMethod<&ReadAnythingAppController::IsHighlightOn>("isHighlightOn")
      .SetMethod<&ReadAnythingAppController::GetChildren>("getChildren")
      .SetMethod<&ReadAnythingAppController::GetTextDirection>(
          "getTextDirection")
      .SetMethod<&ReadAnythingAppController::GetHtmlTag>("getHtmlTag")
      .SetMethod<&ReadAnythingAppController::GetLanguage>("getLanguage")
      .SetMethod<&ReadAnythingAppController::GetTextContent>("getTextContent")
      .SetMethod<&ReadAnythingAppController::GetPrefixText>("getPrefixText")
      .SetMethod<&ReadAnythingAppController::GetUrl>("getUrl")
      .SetMethod<&ReadAnythingAppController::GetHtmlId>("getHtmlId")
      .SetMethod<&ReadAnythingAppController::GetAltText>("getAltText")
      .SetMethod<&ReadAnythingAppController::ShouldBold>("shouldBold")
      .SetMethod<&ReadAnythingAppController::IsOverline>("isOverline")
      .SetMethod<&ReadAnythingAppController::IsSuperscript>("isSuperscript")
      .SetMethod<&ReadAnythingAppController::IsSubscript>("isSubscript")
      .SetMethod<&ReadAnythingAppController::IsLeafNode>("isLeafNode")
      .SetMethod<&ReadAnythingAppController::OnConnected>("onConnected")
      .SetMethod<&ReadAnythingAppController::OnCopy>("onCopy")
      .SetMethod<&ReadAnythingAppController::OnNoTextContent>("onNoTextContent")
      .SetMethod<&ReadAnythingAppController::UpdateWordsSeen>("updateWordsSeen")
      .SetMethod<&ReadAnythingAppController::LogEmptyState>("logEmptyState")
      .SetMethod<&ReadAnythingAppController::UpdateWordsHeard>(
          "updateWordsHeard")
      .SetMethod<&ReadAnythingAppController::OnFontSizeChanged>(
          "onFontSizeChanged")
      .SetMethod<&ReadAnythingAppController::OnFontSizeReset>("onFontSizeReset")
      .SetMethod<&ReadAnythingAppController::OnImagesEnabledToggled>(
          "onImagesEnabledToggled")
      .SetMethod<&ReadAnythingAppController::OnLinksEnabledToggled>(
          "onLinksEnabledToggled")
      .SetMethod<&ReadAnythingAppController::OnTranslationRequested>(
          "onTranslationRequested")
      .SetMethod<&ReadAnythingAppController::OnSendFeedback>("onSendFeedback")
      .SetMethod<&ReadAnythingAppController::OnScroll>("onScroll")
      .SetMethod<&ReadAnythingAppController::OnLinkClicked>("onLinkClicked")
      .SetMethod<&ReadAnythingAppController::OnLetterSpacingChange>(
          "onLetterSpacingChange")
      .SetMethod<&ReadAnythingAppController::OnLineSpacingChange>(
          "onLineSpacingChange")
      .SetMethod<&ReadAnythingAppController::OnThemeChange>("onThemeChange")
      .SetMethod<&ReadAnythingAppController::OnFontChange>("onFontChange")
      .SetMethod<&ReadAnythingAppController::OnSpeechRateChange>(
          "onSpeechRateChange")
      .SetMethod<&ReadAnythingAppController::GetStoredVoice>("getStoredVoice")
      .SetMethod<&ReadAnythingAppController::OnVoiceChange>("onVoiceChange")
      .SetMethod<&ReadAnythingAppController::LogExtensionState>(
          "logExtensionState")
      .SetMethod<&ReadAnythingAppController::OnLanguagePrefChange>(
          "onLanguagePrefChange")
      .SetMethod<&ReadAnythingAppController::GetLanguagesEnabledInPref>(
          "getLanguagesEnabledInPref")
      .SetMethod<&ReadAnythingAppController::OnHighlightGranularityChanged>(
          "onHighlightGranularityChanged")
      .SetMethod<&ReadAnythingAppController::OnLineFocusChanged>(
          "onLineFocusChanged")
      .SetMethod<&ReadAnythingAppController::GetLineSpacingValue>(
          "getLineSpacingValue")
      .SetMethod<&ReadAnythingAppController::GetLetterSpacingValue>(
          "getLetterSpacingValue")
      .SetMethod<&ReadAnythingAppController::OnSelectionChange>(
          "onSelectionChange")
      .SetMethod<&ReadAnythingAppController::OnCollapseSelection>(
          "onCollapseSelection")
      .SetMethod<&ReadAnythingAppController::OnDistilled>("onDistilled")
      .SetProperty<&ReadAnythingAppController::GetSupportedFonts>(
          "supportedFonts")
      .SetProperty<&ReadAnythingAppController::GetAllFonts>("allFonts")
      .SetMethod<&ReadAnythingAppController::ShouldShowUI>("shouldShowUi")
      .SetMethod<&ReadAnythingAppController::GetOriginalPageMetrics>(
          "getOriginalPageMetrics")
      .SetMethod<&ReadAnythingAppController::GetKeyPointsRegex>(
          "getKeyPointsRegex")
      .SetMethod<&ReadAnythingAppController::OnIsSpeechActiveChanged>(
          "onIsSpeechActiveChanged")
      .SetMethod<&ReadAnythingAppController::OnIsAudioCurrentlyPlayingChanged>(
          "onIsAudioCurrentlyPlayingChanged")
      .SetMethod<&ReadAnythingAppController::OnAiPlaybackStateChanged>(
          "onAiPlaybackStateChanged")
      .SetMethod<&ReadAnythingAppController::SendAiPlaybackFeedback>(
          "sendAiPlaybackFeedback")
      .SetMethod<&ReadAnythingAppController::RequestImageData>(
          "requestImageData")
      .SetMethod<&ReadAnythingAppController::GetImageBitmap>("getImageBitmap")
      .SetMethod<&ReadAnythingAppController::GetDisplayNameForLocale>(
          "getDisplayNameForLocale")
      .SetMethod<&ReadAnythingAppController::IncrementMetricCount>(
          "incrementMetricCount")
      .SetMethod<&ReadAnythingAppController::LogSpeechStop>("logSpeechStop")
      .SetMethod<&ReadAnythingAppController::StartLineFocusSession>(
          "startLineFocusSession")
      .SetMethod<&ReadAnythingAppController::LogLineFocusSession>(
          "logLineFocusSession")
      .SetMethod<&ReadAnythingAppController::AddLineFocusScrollDistance>(
          "addLineFocusScrollDistance")
      .SetMethod<&ReadAnythingAppController::AddLineFocusMouseDistance>(
          "addLineFocusMouseDistance")
      .SetMethod<&ReadAnythingAppController::IncrementLineFocusKeyboardLines>(
          "incrementLineFocusKeyboardLines")
      .SetMethod<&ReadAnythingAppController::IncrementLineFocusSpeechLines>(
          "incrementLineFocusSpeechLines")
      .SetMethod<&ReadAnythingAppController::SendGetVoicePackInfoRequest>(
          "sendGetVoicePackInfoRequest")
      .SetMethod<&ReadAnythingAppController::SendInstallVoicePackRequest>(
          "sendInstallVoicePackRequest")
      .SetMethod<&ReadAnythingAppController::SendUninstallVoiceRequest>(
          "sendUninstallVoiceRequest")
      .SetMethod<&ReadAnythingAppController::RequestPhraseBoundaries>(
          "requestPhraseBoundaries")
      .SetMethod<&ReadAnythingAppController::GetValidatedFontName>(
          "getValidatedFontName")
      .SetMethod<&ReadAnythingAppController::TogglePresentation>(
          "togglePresentation")
      .SetMethod<&ReadAnythingAppController::CloseUI>("close")
      .SetMethod<&ReadAnythingAppController::TogglePinState>("togglePinState")
      .SetMethod<&ReadAnythingAppController::SendPinStateRequest>(
          "sendPinStateRequest")
      .SetMethod<&ReadAnythingAppController::OnSpeechEngineFirstStall>(
          "onSpeechEngineFirstStall")
      .SetMethod<&ReadAnythingAppController::OnSpeechEngineStalled>(
          "onSpeechEngineStalled")
      .SetMethod<&ReadAnythingAppController::OnRenderedTextBlocksAvailable>(
          "onRenderedTextBlocksAvailable")
      .SetMethod<&ReadAnythingAppController::GetAXMapping>("getAxMapping")
      .SetMethod<&ReadAnythingAppController::AttemptLogEarlySelection>(
          "attemptLogEarlySelection");
}

ui::AXNodeID ReadAnythingAppController::RootId() const {
  ui::AXSerializableTree* tree = model_.GetActiveTree();
  // Fail gracefully if RootId() is ever called with an invalid active tree.
  DUMP_WILL_BE_CHECK(tree);
  if (!tree) {
    return ui::kInvalidAXNodeID;
  }

  DUMP_WILL_BE_CHECK(tree->root());
  if (!tree->root()) {
    return ui::kInvalidAXNodeID;
  }
  return tree->root()->id();
}

ui::AXNodeID ReadAnythingAppController::StartNodeId() const {
  return model_.start_node_id();
}

int ReadAnythingAppController::StartOffset() const {
  return model_.start_offset();
}

ui::AXNodeID ReadAnythingAppController::EndNodeId() const {
  return model_.end_node_id();
}

int ReadAnythingAppController::EndOffset() const {
  return model_.end_offset();
}

bool ReadAnythingAppController::HasValidSelection() const {
  return model_.has_selection();
}

std::string ReadAnythingAppController::FontName() const {
  return model_.font_name();
}

float ReadAnythingAppController::FontSize() const {
  return model_.font_size();
}

bool ReadAnythingAppController::LinksEnabled() const {
  return model_.links_enabled();
}

bool ReadAnythingAppController::ImagesEnabled() const {
  return model_.images_enabled();
}

bool ReadAnythingAppController::IsPhraseHighlightingEnabled() const {
  return features::IsReadAnythingReadAloudPhraseHighlightingEnabled();
}

void ReadAnythingAppController::OnPinStatusReceived(bool pin_state) {
  ExecuteJavaScript("chrome.readingMode.onPinStateReceived(" +
                    base::ToString(pin_state) + ")");
}

int ReadAnythingAppController::LetterSpacing() const {
  return std::to_underlying(model_.letter_spacing());
}

int ReadAnythingAppController::LineSpacing() const {
  return std::to_underlying(model_.line_spacing());
}

int ReadAnythingAppController::ColorTheme() const {
  return std::to_underlying(model_.color_theme());
}

double ReadAnythingAppController::SpeechRate() const {
  return read_aloud_model_.speech_rate();
}

std::string ReadAnythingAppController::GetStoredVoice() const {
  const std::string* const voice =
      read_aloud_model_.voices().FindString(model_.base_language_code());
  return voice ? *voice : std::string();
}

std::vector<std::string> ReadAnythingAppController::GetLanguagesEnabledInPref()
    const {
  std::vector<std::string> languages_enabled_in_pref;
  for (const base::Value& value :
       read_aloud_model_.languages_enabled_in_pref()) {
    languages_enabled_in_pref.push_back(value.GetString());
  }
  return languages_enabled_in_pref;
}

int ReadAnythingAppController::HighlightGranularity() const {
  return read_aloud_model_.highlight_granularity();
}

int ReadAnythingAppController::LastNonDisabledLineFocus() const {
  return std::to_underlying(model_.last_non_disabled_line_focus());
}

bool ReadAnythingAppController::IsLineFocusOn() const {
  return model_.line_focus_enabled();
}

int ReadAnythingAppController::StandardLineSpacing() const {
  return std::to_underlying(read_anything::mojom::LineSpacing::kStandard);
}

int ReadAnythingAppController::LooseLineSpacing() const {
  return std::to_underlying(read_anything::mojom::LineSpacing::kLoose);
}

int ReadAnythingAppController::VeryLooseLineSpacing() const {
  return std::to_underlying(read_anything::mojom::LineSpacing::kVeryLoose);
}

int ReadAnythingAppController::StandardLetterSpacing() const {
  return std::to_underlying(read_anything::mojom::LetterSpacing::kStandard);
}

int ReadAnythingAppController::WideLetterSpacing() const {
  return std::to_underlying(read_anything::mojom::LetterSpacing::kWide);
}

int ReadAnythingAppController::VeryWideLetterSpacing() const {
  return std::to_underlying(read_anything::mojom::LetterSpacing::kVeryWide);
}

int ReadAnythingAppController::DefaultTheme() const {
  return std::to_underlying(read_anything::mojom::Colors::kDefault);
}

int ReadAnythingAppController::LightTheme() const {
  return std::to_underlying(read_anything::mojom::Colors::kLight);
}

int ReadAnythingAppController::DarkTheme() const {
  return std::to_underlying(read_anything::mojom::Colors::kDark);
}

int ReadAnythingAppController::YellowTheme() const {
  return std::to_underlying(read_anything::mojom::Colors::kYellow);
}

int ReadAnythingAppController::BlueTheme() const {
  return std::to_underlying(read_anything::mojom::Colors::kBlue);
}

int ReadAnythingAppController::HighContrastTheme() const {
  return std::to_underlying(read_anything::mojom::Colors::kHighContrast);
}

int ReadAnythingAppController::LowContrastLightTheme() const {
  return std::to_underlying(read_anything::mojom::Colors::kLowContrastLight);
}

int ReadAnythingAppController::LowContrastDarkTheme() const {
  return std::to_underlying(read_anything::mojom::Colors::kLowContrastDark);
}

bool ReadAnythingAppController::IsHighlightOn() {
  return read_aloud_model_.IsHighlightOn();
}

int ReadAnythingAppController::AutoHighlighting() const {
  return static_cast<int>(read_anything::mojom::HighlightGranularity::kOn);
}

int ReadAnythingAppController::WordHighlighting() const {
  return static_cast<int>(read_anything::mojom::HighlightGranularity::kWord);
}

int ReadAnythingAppController::PhraseHighlighting() const {
  return static_cast<int>(read_anything::mojom::HighlightGranularity::kPhrase);
}

int ReadAnythingAppController::SentenceHighlighting() const {
  return static_cast<int>(
      read_anything::mojom::HighlightGranularity::kSentence);
}

int ReadAnythingAppController::NoHighlighting() const {
  return static_cast<int>(read_anything::mojom::HighlightGranularity::kOff);
}

int ReadAnythingAppController::PauseButtonStopSource() const {
  return std::to_underlying(ReadAloudAppModel::ReadAloudStopSource::kButton);
}

int ReadAnythingAppController::KeyboardShortcutStopSource() const {
  return std::to_underlying(
      ReadAloudAppModel::ReadAloudStopSource::kKeyboardShortcut);
}

int ReadAnythingAppController::EngineInterruptStopSource() const {
  return std::to_underlying(
      ReadAloudAppModel::ReadAloudStopSource::kEngineInterrupt);
}

int ReadAnythingAppController::EngineErrorStopSource() const {
  return std::to_underlying(
      ReadAloudAppModel::ReadAloudStopSource::kEngineError);
}

int ReadAnythingAppController::ContentFinishedStopSource() const {
  return std::to_underlying(
      ReadAloudAppModel::ReadAloudStopSource::kFinishContent);
}

int ReadAnythingAppController::UnexpectedUpdateContentStopSource() const {
  return std::to_underlying(
      ReadAloudAppModel::ReadAloudStopSource::kUnexpectedUpdateContent);
}

int ReadAnythingAppController::LineFocusOff() const {
  return std::to_underlying(read_anything::mojom::LineFocus::kOff);
}

int ReadAnythingAppController::LineFocusSmallStaticWindow() const {
  return std::to_underlying(
      read_anything::mojom::LineFocus::kSmallStaticWindow);
}

int ReadAnythingAppController::LineFocusMediumStaticWindow() const {
  return std::to_underlying(
      read_anything::mojom::LineFocus::kMediumStaticWindow);
}

int ReadAnythingAppController::LineFocusLargeStaticWindow() const {
  return std::to_underlying(
      read_anything::mojom::LineFocus::kLargeStaticWindow);
}

int ReadAnythingAppController::LineFocusSmallCursorWindow() const {
  return std::to_underlying(
      read_anything::mojom::LineFocus::kSmallCursorWindow);
}

int ReadAnythingAppController::LineFocusMediumCursorWindow() const {
  return std::to_underlying(
      read_anything::mojom::LineFocus::kMediumCursorWindow);
}

int ReadAnythingAppController::LineFocusLargeCursorWindow() const {
  return std::to_underlying(
      read_anything::mojom::LineFocus::kLargeCursorWindow);
}

int ReadAnythingAppController::LineFocusStaticLine() const {
  return std::to_underlying(read_anything::mojom::LineFocus::kLineStatic);
}

int ReadAnythingAppController::LineFocusCursorLine() const {
  return std::to_underlying(read_anything::mojom::LineFocus::kLineCursor);
}

int ReadAnythingAppController::MaxLineWidth() const {
  return a11y::kMaxLineWidth;
}

int ReadAnythingAppController::ActivePresentationState() const {
  return std::to_underlying(model_.active_presentation_state());
}

int ReadAnythingAppController::InHiddenPresentationState() const {
  return std::to_underlying(
      read_anything::mojom::ReadAnythingPresentationState::kInactive);
}

int ReadAnythingAppController::InSidePanelPresentationState() const {
  return std::to_underlying(
      read_anything::mojom::ReadAnythingPresentationState::kInSidePanel);
}

int ReadAnythingAppController::InImmersiveOverlayPresentationState() const {
  return std::to_underlying(
      read_anything::mojom::ReadAnythingPresentationState::kInImmersiveOverlay);
}

int ReadAnythingAppController::DistillationTypeScreen2x() const {
  return static_cast<int>(ReadAnythingAppModel::DistillationMethod::kScreen2x);
}

int ReadAnythingAppController::DistillationTypeReadability() const {
  return static_cast<int>(
      ReadAnythingAppModel::DistillationMethod::kReadability);
}

bool ReadAnythingAppController::IsInSelectionMode() const {
  return model_.side_panel_distillation_mode() ==
         ReadAnythingAppModel::SidePanelDistillationMode::kSelection;
}

std::vector<ui::AXNodeID> ReadAnythingAppController::GetChildren(
    ui::AXNodeID ax_node_id) const {
  std::vector<ui::AXNodeID> child_ids;
  ui::AXNode* ax_node = model_.GetAXNode(ax_node_id);
  DCHECK(ax_node);
  const std::set<ui::AXNodeID>* node_ids = model_.GetCurrentlyVisibleNodes();
  for (auto it = ax_node->UnignoredChildrenBegin();
       it != ax_node->UnignoredChildrenEnd(); ++it) {
    if (node_ids->contains(it->id())) {
      child_ids.push_back(it->id());
    }
  }
  return child_ids;
}

std::string ReadAnythingAppController::GetHtmlTag(
    ui::AXNodeID ax_node_id) const {
  ui::AXNode* ax_node = model_.GetAXNode(ax_node_id);
  DCHECK(ax_node);

  return a11y::GetHtmlTag(ax_node, IsPdf(), model_.IsDocs());
}

std::string ReadAnythingAppController::GetLanguage(
    ui::AXNodeID ax_node_id) const {
  ui::AXNode* ax_node = model_.GetAXNode(ax_node_id);
  DCHECK(ax_node);
  if (model_.NodeIsContentNode(ax_node_id)) {
    return ax_node->GetLanguage();
  }
  return ax_node->GetStringAttribute(ax::mojom::StringAttribute::kLanguage);
}

std::u16string ReadAnythingAppController::GetTextContent(
    ui::AXNodeID ax_node_id) const {
  ui::AXNode* ax_node = model_.GetAXNode(ax_node_id);
  DUMP_WILL_BE_CHECK(ax_node);
  if (!ax_node) {
    return std::u16string();
  }

  return a11y::GetTextContent(ax_node, IsPdf(), IsGoogleDocs());
}

std::u16string ReadAnythingAppController::GetPrefixText(
    ui::AXNodeID ax_node_id) const {
  ui::AXNode* ax_node = model_.GetAXNode(ax_node_id);
  DUMP_WILL_BE_CHECK(ax_node);
  if (!ax_node) {
    return std::u16string();
  }

  return a11y::GetPrefixText(ax_node, IsPdf(), IsGoogleDocs());
}

std::string ReadAnythingAppController::GetTextDirection(
    ui::AXNodeID ax_node_id) const {
  ui::AXNode* ax_node = model_.GetAXNode(ax_node_id);
  if (!ax_node) {
    return std::string();
  }

  auto text_direction = static_cast<ax::mojom::WritingDirection>(
      ax_node->GetIntAttribute(ax::mojom::IntAttribute::kTextDirection));

  // Vertical writing is displayed horizontally with "auto".
  switch (text_direction) {
    case ax::mojom::WritingDirection::kLtr:
      return "ltr";
    case ax::mojom::WritingDirection::kRtl:
      return "rtl";
    case ax::mojom::WritingDirection::kTtb:
      return "auto";
    case ax::mojom::WritingDirection::kBtt:
      return "auto";
    default:
      return std::string();
  }
}

std::string ReadAnythingAppController::GetUrl(ui::AXNodeID ax_node_id) const {
  ui::AXNode* ax_node = model_.GetAXNode(ax_node_id);
  DCHECK(ax_node);
  const std::string& url =
      ax_node->GetStringAttribute(ax::mojom::StringAttribute::kUrl);

  // Prevent XSS from href attribute, which could be set to a script instead
  // of a valid website.
  if (url::FindAndCompareScheme(url, "http", nullptr) ||
      url::FindAndCompareScheme(url, "https", nullptr)) {
    return url;
  }
  return "";
}

std::string ReadAnythingAppController::GetDocumentUrl() const {
  // During rapid navigations, the active tree ID can temporarily point to a
  // tree not yet loaded in the model. Check if the tree exists first.
  if (!model_.ContainsTree(model_.active_tree_id())) {
    return "";
  }
  ui::AXSerializableTree* tree = model_.GetActiveTree();
  if (!tree) {
    return "";
  }
  ui::AXNode* doc_root = tree->root();
  if (!doc_root) {
    return "";
  }
  return doc_root->GetStringAttribute(ax::mojom::StringAttribute::kUrl);
}

std::string ReadAnythingAppController::GetHtmlId(
    ui::AXNodeID ax_node_id) const {
  // During rapid navigations, the active tree ID can temporarily point to a
  // tree not yet loaded in the model. Check if the tree exists first.
  if (!model_.ContainsTree(model_.active_tree_id())) {
    return "";
  }
  ui::AXNode* ax_node = model_.GetAXNode(ax_node_id);
  if (!ax_node) {
    return "";
  }
  return ax_node->GetStringAttribute(ax::mojom::StringAttribute::kHtmlId);
}

void ReadAnythingAppController::ApplyPresentationState(
    read_anything::mojom::ReadAnythingPresentationState presentation_state) {
  model_.set_active_presentation_state(presentation_state);
  ExecuteJavaScript("chrome.readingMode.onPresentationStateReceived(" +
                    base::ToString(static_cast<int>(presentation_state)) +
                    ");");
}

void ReadAnythingAppController::SendPinStateRequest() {
  page_handler_->SendPinStateRequest();
}

void ReadAnythingAppController::SendGetVoicePackInfoRequest(
    const std::string& language) const {
  page_handler_->GetVoicePackInfo(language);
}

void ReadAnythingAppController::OnGetVoicePackInfo(
    read_anything::mojom::VoicePackInfoPtr voice_pack_info) {
  std::string status =
      voice_pack_info->pack_state->is_installation_state()
          ? base::ToString(
                voice_pack_info->pack_state->get_installation_state())
          : base::ToString(voice_pack_info->pack_state->get_error_code());

  ExecuteJavaScript("chrome.readingMode.updateVoicePackStatus(" +
                    base::GetQuotedJSONString(voice_pack_info->language) +
                    ", " + base::GetQuotedJSONString(status) + ");");
}

void ReadAnythingAppController::SendInstallVoicePackRequest(
    const std::string& language) const {
  page_handler_->InstallVoicePack(language);
}

void ReadAnythingAppController::SendUninstallVoiceRequest(
    const std::string& language) const {
  page_handler_->UninstallVoice(language);
}

std::string ReadAnythingAppController::GetAltText(
    ui::AXNodeID ax_node_id) const {
  ui::AXNode* node = model_.GetAXNode(ax_node_id);
  CHECK(node);
  return a11y::GetAltText(node);
}

bool ReadAnythingAppController::ShouldBold(ui::AXNodeID ax_node_id) const {
  ui::AXNode* ax_node = model_.GetAXNode(ax_node_id);
  DCHECK(ax_node);
  if (!ax_node) {
    return false;
  }
  bool is_bold = ax_node->HasTextStyle(ax::mojom::TextStyle::kBold);
  bool is_italic = ax_node->HasTextStyle(ax::mojom::TextStyle::kItalic);
  bool is_underline = ax_node->HasTextStyle(ax::mojom::TextStyle::kUnderline);
  if (is_bold || is_italic || is_underline) {
    return true;
  }

  if (!features::IsPdfAccessibilityHeuristicEnhancementsEnabled() || !IsPdf()) {
    return false;
  }

  // TextStyle::kBold is only marked true on PDFs for font weights >= 700.
  // Return true for ShouldBold if the font weight is at least semi-bold.
  static constexpr int kSemiBoldFontWeight = 600;
  float font_weight =
      ax_node->GetFloatAttribute(ax::mojom::FloatAttribute::kFontWeight);
  return font_weight >= kSemiBoldFontWeight;
}

bool ReadAnythingAppController::IsOverline(ui::AXNodeID ax_node_id) const {
  ui::AXNode* ax_node = model_.GetAXNode(ax_node_id);
  DCHECK(ax_node);
  if (!ax_node) {
    return false;
  }
  return ax_node->HasTextStyle(ax::mojom::TextStyle::kOverline);
}

bool ReadAnythingAppController::IsSuperscript(ui::AXNodeID ax_node_id) const {
  // Outside of PDFs, superscripts already come with a <sup> html tag, so
  // wrapping the text node again would nest the markup.
  if (!IsPdf() || !features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    return false;
  }
  ui::AXNode* ax_node = model_.GetAXNode(ax_node_id);
  DCHECK(ax_node);
  if (!ax_node) {
    return false;
  }
  return a11y::IsSuperscript(ax_node);
}

bool ReadAnythingAppController::IsSubscript(ui::AXNodeID ax_node_id) const {
  // Outside of PDFs, subscripts already come with a <sub> html tag, so
  // wrapping the text node again would nest the markup.
  if (!IsPdf() || !features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    return false;
  }
  ui::AXNode* ax_node = model_.GetAXNode(ax_node_id);
  DCHECK(ax_node);
  if (!ax_node) {
    return false;
  }
  return a11y::IsSubscript(ax_node);
}

bool ReadAnythingAppController::IsLeafNode(ui::AXNodeID ax_node_id) const {
  ui::AXNode* ax_node = model_.GetAXNode(ax_node_id);
  DCHECK(ax_node);
  if (!ax_node) {
    return false;
  }
  return ax_node->IsLeaf();
}

bool ReadAnythingAppController::IsImprovedReadAloudEnabled() const {
  return features::IsImprovedReadAloudEnabled();
}

bool ReadAnythingAppController::IsReadAnythingImprovedUiEnabled() const {
  return features::IsReadAnythingImprovedUiEnabled();
}

bool ReadAnythingAppController::
    IsReadAnythingReadAloudExperimentalPlaybackUiEnabled() const {
  return features::IsReadAnythingReadAloudExperimentalPlaybackUiEnabled();
}

bool ReadAnythingAppController::IsReadAnythingTranslateEntryPointEnabled()
    const {
  return features::IsReadAnythingTranslateEntryPointEnabled();
}

bool ReadAnythingAppController::IsReadAnythingSendFeedbackEnabled() const {
  return features::IsReadAnythingSendFeedbackEnabled();
}

bool ReadAnythingAppController::IsTranslatePdfEnabled() const {
  return base::FeatureList::IsEnabled(translate::kEnableTranslatePdf);
}

// Returns true if the experimental flag allowing testing with alternative
// distillation methods such as Readability.js is enabled.
bool ReadAnythingAppController::IsReadabilityEnabled() const {
  return features::IsReadAnythingWithReadabilityEnabled();
}

bool ReadAnythingAppController::IsGoogleDocs() const {
  return model_.IsDocs();
}

bool ReadAnythingAppController::IsPdf() const {
  return model_.IsPdf();
}

bool ReadAnythingAppController::IsContentTranslated() const {
  return IsTranslatePdfEnabled() &&
         model_.is_content_translated();
}

std::vector<std::string> ReadAnythingAppController::GetSupportedFonts() {
  return model_.supported_fonts();
}

std::string ReadAnythingAppController::GetValidatedFontName(
    const std::string& font) const {
  std::string validated_font = font;
  if (!std::ranges::contains(model_.supported_fonts(), validated_font)) {
    validated_font = model_.supported_fonts().front();
  }
  if (validated_font == "Serif" || validated_font == "Sans-serif") {
    return base::ToLowerASCII(validated_font);
  }
  return validated_font.contains(' ')
             ? base::StrCat({"\"", validated_font, "\""})
             : validated_font;
}

std::vector<std::string> ReadAnythingAppController::GetAllFonts() const {
  return ::GetSupportedFonts({});
}

void ReadAnythingAppController::RequestImageData(ui::AXNodeID node_id) const {
  DUMP_WILL_BE_CHECK(model_.GetAXNode(node_id));
  auto target_tree_id = model_.active_tree_id();
  CHECK_NE(target_tree_id, ui::AXTreeIDUnknown());
  page_handler_->OnImageDataRequested(target_tree_id, node_id);
}

void ReadAnythingAppController::OnImageDataDownloaded(
    const ui::AXTreeID& tree_id,
    ui::AXNodeID node_id,
    const SkBitmap& image) {
  // If the tree has changed since the request, do nothing with the downloaded
  // image.
  if (tree_id != model_.active_tree_id()) {
    return;
  }
  // If the image no longer exists on the tree, do nothing with the downloaded
  // image.
  if (!model_.GetAXNode(node_id)) {
    return;
  }
  // Temporarily store the image so that javascript can fetch it.
  downloaded_images_[node_id] = image;
  // Notify javascript to fetch the image.
  ExecuteJavaScript("chrome.readingMode.onImageDownloaded(" +
                    base::ToString(node_id) + ")");
}

v8::Local<v8::Value> ReadAnythingAppController::GetImageBitmap(
    ui::AXNodeID node_id) {
  // Get the isolate for reading mode.
  v8::Isolate* isolate =
      render_frame()->GetWebFrame()->GetAgentGroupScheduler()->Isolate();

  if (auto itr = downloaded_images_.find(node_id);
      itr != downloaded_images_.end()) {
    // Don't reference itr again.
    SkBitmap bitmap = std::move(itr->second);
    // Remove the downloaded image from the map.
    downloaded_images_.erase(node_id);
    ui::AXNode* node = model_.GetAXNode(node_id);
    DUMP_WILL_BE_CHECK(node);
    if (bitmap.empty() || !node) {
      return v8::Undefined(isolate);
    }

    // Convert to RGBA and copy into the array buffer in a single pass.
    SkImageInfo rgba_info =
        bitmap.info().makeColorType(SkColorType::kRGBA_8888_SkColorType);
    size_t size = rgba_info.computeMinByteSize();
    if (SkImageInfo::ByteSizeOverflowed(size)) {
      return v8::Undefined(isolate);
    }
    // Create an array buffer with the image bytes.
    v8::Local<v8::ArrayBuffer> buffer = v8::ArrayBuffer::New(isolate, size);
    // Copy the memory in.
    if (!bitmap.readPixels(rgba_info, buffer->GetBackingStore()->Data(),
                           rgba_info.minRowBytes(), 0, 0)) {
      return v8::Undefined(isolate);
    }
    // Create a clamped array so we can create an ImageData object on the
    // javascript side.
    v8::Local<v8::Uint8ClampedArray> array =
        v8::Uint8ClampedArray::New(buffer, 0, size);

    // Create an object with the image data and height, as well as a scale
    // factor.
    int width = bitmap.width();
    int height = bitmap.height();
    float scale = (node->data().relative_bounds.bounds.width()) / width;
    v8::Local<v8::Object> obj = v8::Object::New(isolate);
    auto created = obj->DefineOwnProperty(
        isolate->GetCurrentContext(),
        v8::String::NewFromUtf8(isolate, "data").ToLocalChecked(), array);
    created = obj->DefineOwnProperty(
        isolate->GetCurrentContext(),
        v8::String::NewFromUtf8(isolate, "width").ToLocalChecked(),
        v8::Number::New(isolate, width));
    created = obj->DefineOwnProperty(
        isolate->GetCurrentContext(),
        v8::String::NewFromUtf8(isolate, "height").ToLocalChecked(),
        v8::Number::New(isolate, height));
    created = obj->DefineOwnProperty(
        isolate->GetCurrentContext(),
        v8::String::NewFromUtf8(isolate, "scale").ToLocalChecked(),
        v8::Number::New(isolate, scale));

    return obj;
  }
  // If there wasn't an image, return undefined.
  return v8::Undefined(isolate);
}

const std::string ReadAnythingAppController::GetDisplayNameForLocale(
    const std::string& locale,
    const std::string& display_locale) const {
  bool found_valid_result = false;
  std::string locale_result;
  if (base::i18n::LanguageTagConverter::GetInstance()
          .FromString(locale)
          .has_value() &&
      base::i18n::LanguageTagConverter::GetInstance()
          .FromString(display_locale)
          .has_value()) {
    locale_result = base::UTF16ToUTF8(l10n_util::GetDisplayNameForLocale(
        locale, display_locale, /*is_for_ui=*/true));
    // Check for valid locales before getting the display name.
    // The ICU Locale class returns "und" for undetermined locales, and
    // returns the locale string directly if it has no translation.
    // Treat these cases as invalid results.
    found_valid_result =
        locale_result != kUndeterminedLocale && locale_result != locale;
  }

  // Return an empty string to communicate there's no display name.
  if (!found_valid_result) {
    locale_result = std::string();
  } else {
    locale_result[0] = std::toupper(locale_result[0]);
  }

  return locale_result;
}

const std::string& ReadAnythingAppController::GetLanguageCodeForSpeech() const {
  return model_.base_language_code();
}

int ReadAnythingAppController::GetDistillationMethod() const {
  return static_cast<int>(model_.current_content_distillation_method());
}

bool ReadAnythingAppController::RequiresDistillation() {
  // Readability distillation doesn't queue distillations so return false.
  if (model_.is_readability_next_distillation_method()) {
    return false;
  }
  return model_.requires_distillation();
}

const std::string& ReadAnythingAppController::GetDefaultLanguageCodeForSpeech()
    const {
  return read_aloud_model_.default_language_code();
}

void ReadAnythingAppController::OnConnected() {
  // This needs to be logged here in the controller so we can base it off of
  // the controller's constructor time.
  base::UmaHistogramLongTimes(
      "Accessibility.ReadAnything.TimeFromEntryTriggeredToWebUIConnected",
      base::TimeTicks::Now() - renderer_load_triggered_time_ms_);
  mojo::PendingReceiver<read_anything::mojom::UntrustedPageHandlerFactory>
      page_handler_factory_receiver =
          page_handler_factory_.BindNewPipeAndPassReceiver();
  page_handler_factory_->CreateUntrustedPageHandler(
      receiver_.BindNewPipeAndPassRemote(),
      page_handler_.BindNewPipeAndPassReceiver());
  render_frame()->GetBrowserInterfaceBroker().GetInterface(
      std::move(page_handler_factory_receiver));

  // Asynchronously check the availability of the sequence-bound dependency
  // parser model used by phrase-based highlighting.
  if (features::IsReadAnythingReadAloudPhraseHighlightingEnabled()) {
    read_aloud_model_.GetDependencyParserModel()
        .AsyncCall(&DependencyParserModel::IsAvailable)
        .Then(base::BindOnce(&ReadAnythingAppController::
                                 OnDependencyParserModelAvailabilityChecked,
                             weak_ptr_factory_.GetWeakPtr()));
  }
  SetDistillationState(
      read_anything::mojom::ReadAnythingDistillationState::kNotAttempted);
}

void ReadAnythingAppController::OnDependencyParserModelAvailabilityChecked(
    bool is_available) {
  if (!features::IsReadAnythingReadAloudPhraseHighlightingEnabled() ||
      is_available) {
    return;
  }

  page_handler_->GetDependencyParserModel(
      base::BindOnce(&ReadAnythingAppController::UpdateDependencyParserModel,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ReadAnythingAppController::OnCopy() const {
  page_handler_->OnCopy();
}

void ReadAnythingAppController::OnNoTextContent() {
  if (model_.is_readability_next_distillation_method()) {
    // Fall back to Screen2x if the drawn Readability content has no text. When
    // the current method is Screen2x, this is an empty selection instead.
    if (model_.is_readability_current_distillation_method()) {
      model_.FallbackToScreen2x();
      DistillNewTree();
    }
    return;
  }
  Distill();
}

void ReadAnythingAppController::OnDistilled(int word_count) {
  model_.set_words_distilled(word_count);
  if (model_.current_content_distillation_method() ==
      ReadAnythingAppModel::DistillationMethod::kReadability) {
    base::UmaHistogramCustomCounts(
        "Accessibility.ReadAnything.WordsDistilledByReadability", word_count, 1,
        kMaxWordsConsumed, kWordsConsumedBuckets);
  }
  base::UmaHistogramCustomCounts(
      "Accessibility.ReadAnything.WordsDistilledOnNewPage", word_count, 1,
      kMaxWordsConsumed, kWordsConsumedBuckets);
}

v8::Local<v8::Value> ReadAnythingAppController::GetOriginalPageMetrics() {
  v8::Isolate* isolate =
      render_frame()->GetWebFrame()->GetAgentGroupScheduler()->Isolate();
  v8::Local<v8::Object> obj = v8::Object::New(isolate);
  gin::Dictionary dict(isolate, obj);

  ReadAnythingAppModel::OriginalPageMetrics metrics =
      model_.GetOriginalPageMetrics();
  dict.Set("hasMathML", metrics.has_mathml);
  dict.Set("maybeHasKeyPoints", metrics.maybe_has_key_points);
  return obj;
}

std::string ReadAnythingAppController::GetKeyPointsRegex() const {
  return model_.GetKeyPointsRegex();
}

void ReadAnythingAppController::UpdateWordsSeen(int words_seen) {
  model_.set_words_seen(words_seen);
}

void ReadAnythingAppController::UpdateWordsHeard(int words_heard) {
  model_.set_words_heard(words_heard);
}

void ReadAnythingAppController::OnFontSizeChanged(bool increase) {
  model_.AdjustTextSize(increase ? 1 : -1);
  page_handler_->OnFontSizeChange(model_.font_size());
}

void ReadAnythingAppController::OnFontSizeReset() {
  model_.ResetTextSize();
  page_handler_->OnFontSizeChange(model_.font_size());
}

void ReadAnythingAppController::OnLinksEnabledToggled() {
  model_.set_links_enabled(!model_.links_enabled());
  page_handler_->OnLinksEnabledChanged(model_.links_enabled());
}

void ReadAnythingAppController::OnTranslationRequested() {
  if (!IsReadAnythingTranslateEntryPointEnabled()) {
    return;
  }
  page_handler_->OnTranslationRequested();
}

void ReadAnythingAppController::OnSendFeedback() {
  if (!IsReadAnythingSendFeedbackEnabled()) {
    return;
  }
  page_handler_->OnSendFeedback();
}

void ReadAnythingAppController::OnImagesEnabledToggled() {
  model_.set_images_enabled(!model_.images_enabled());
  page_handler_->OnImagesEnabledChanged(model_.images_enabled());
}

void ReadAnythingAppController::OnScroll(bool on_selection) const {
  model_.OnScroll(on_selection, /* from_reading_mode= */ true);
}

void ReadAnythingAppController::OnLinkClicked(ui::AXNodeID ax_node_id) const {
  DCHECK_NE(model_.active_tree_id(), ui::AXTreeIDUnknown());
  // Prevent link clicks while distillation is in progress, as it means that
  // the tree may have changed in an unexpected way.
  // TODO(crbug.com/40802192): Consider how to show this in a more
  // user-friendly way.
  if (model_.screen2x_distiller_running()) {
    return;
  }
  page_handler_->OnLinkClicked(model_.active_tree_id(), ax_node_id);
}

void ReadAnythingAppController::OnLetterSpacingChange(int value) {
  if (const auto maybe_enum =
          ToEnum<read_anything::mojom::LetterSpacing>(value)) {
    page_handler_->OnLetterSpaceChange(maybe_enum.value());
    model_.set_letter_spacing(maybe_enum.value());
  }
}

void ReadAnythingAppController::OnLineSpacingChange(int value) {
  if (const auto maybe_enum =
          ToEnum<read_anything::mojom::LineSpacing>(value)) {
    page_handler_->OnLineSpaceChange(maybe_enum.value());
    model_.set_line_spacing(maybe_enum.value());
  }
}

void ReadAnythingAppController::OnThemeChange(int value) {
  if (const auto maybe_enum = ToEnum<read_anything::mojom::Colors>(value)) {
    page_handler_->OnColorChange(maybe_enum.value());
    model_.set_color_theme(maybe_enum.value());
  }
}

void ReadAnythingAppController::OnFontChange(const std::string& font) {
  page_handler_->OnFontChange(font);
  model_.set_font_name(font);
}

void ReadAnythingAppController::OnSpeechRateChange(double rate) {
  page_handler_->OnSpeechRateChange(rate);
  read_aloud_model_.set_speech_rate(rate);
}

void ReadAnythingAppController::OnVoiceChange(const std::string& voice,
                                              const std::string& lang) {
  // Store the given voice with the base language. If the user prefers a voice
  // for a specific language, we should always use that voice, regardless of
  // the more specific locale. e.g. if the user prefers the en-UK voice for
  // English pages, use that voice even if the page is marked en-US.
  std::string base_lang = std::string(language::ExtractBaseLanguage(lang));
  page_handler_->OnVoiceChange(voice, base_lang);
  read_aloud_model_.SetVoice(voice, base_lang);
}

void ReadAnythingAppController::LogExtensionState() {
#if !BUILDFLAG(IS_CHROMEOS)
  page_handler_->LogExtensionState();
#endif
}

void ReadAnythingAppController::OnLanguagePrefChange(const std::string& lang,
                                                     bool enabled) {
  page_handler_->OnLanguagePrefChange(lang, enabled);
  read_aloud_model_.SetLanguageEnabled(lang, enabled);
}

void ReadAnythingAppController::OnHighlightGranularityChanged(
    const int granularity) {
  page_handler_->OnHighlightGranularityChanged(
      static_cast<read_anything::mojom::HighlightGranularity>(granularity));
  read_aloud_model_.set_highlight_granularity(granularity);
}

void ReadAnythingAppController::OnLineFocusChanged(
    int current_line_focus,
    int last_non_disabled_line_focus) {
  const auto maybe_current =
      ToEnum<read_anything::mojom::LineFocus>(current_line_focus);
  const auto maybe_last =
      ToEnum<read_anything::mojom::LineFocus>(last_non_disabled_line_focus);
  if (maybe_current && maybe_last) {
    page_handler_->OnLineFocusChanged(maybe_current.value(),
                                      maybe_last.value());
    bool line_focus_on =
        maybe_current.value() != read_anything::mojom::LineFocus::kOff;
    model_.set_line_focus_enabled(line_focus_on);
    model_.set_last_non_disabled_line_focus(maybe_last.value());
  }
}

double ReadAnythingAppController::GetLineSpacingValue(int line_spacing) const {
  using read_anything::mojom::LineSpacing;
  static constexpr auto kEnumToValue =
      base::MakeFixedFlatMap<LineSpacing, double>({
          {LineSpacing::kTightDeprecated, 1.0},
          // This value needs to be at least 1.35 to avoid cutting off
          // descenders with the highlight with larger fonts such as Poppins.
          {LineSpacing::kStandard, 1.35},
          {LineSpacing::kLoose, 1.5},
          {LineSpacing::kVeryLoose, 2.0},
      });
  return kEnumToValue.at(
      ToEnum<LineSpacing>(line_spacing).value_or(LineSpacing::kDefaultValue));
}

double ReadAnythingAppController::GetLetterSpacingValue(
    int letter_spacing) const {
  using read_anything::mojom::LetterSpacing;
  static constexpr auto kEnumToValue =
      base::MakeFixedFlatMap<LetterSpacing, double>({
          {LetterSpacing::kTightDeprecated, -0.05},
          {LetterSpacing::kStandard, 0},
          {LetterSpacing::kWide, 0.05},
          {LetterSpacing::kVeryWide, 0.1},
      });
  return kEnumToValue.at(ToEnum<LetterSpacing>(letter_spacing)
                             .value_or(LetterSpacing::kDefaultValue));
}

void ReadAnythingAppController::OnSelectionChange(ui::AXNodeID anchor_node_id,
                                                  int anchor_offset,
                                                  ui::AXNodeID focus_node_id,
                                                  int focus_offset) {
  DCHECK_NE(model_.active_tree_id(), ui::AXTreeIDUnknown());
  // Prevent link clicks while distillation is in progress, as it means that
  // the tree may have changed in an unexpected way.
  // TODO(crbug.com/40802192): Consider how to show this in a more
  // user-friendly way.
  if (model_.screen2x_distiller_running()) {
    return;
  }

  // Ignore the new selection if it's collapsed, which is created by a simple
  // click, unless there was a previous selection, in which case the click
  // clears the selection, so we should tell the main page to clear too.
  if ((anchor_offset == focus_offset) && (anchor_node_id == focus_node_id)) {
    if (model_.has_selection()) {
      OnCollapseSelection();
    }
    return;
  }

  ui::AXNode* focus_node = model_.GetAXNode(focus_node_id);
  ui::AXNode* anchor_node = model_.GetAXNode(anchor_node_id);
  if (!focus_node || !anchor_node) {
    // Sometimes when the side panel size is adjusted, a focus or anchor node
    // may be null. Return early if this happens.
    return;
  }
  // Some text fields, like Gmail, allow a <div> to be returned as a focus
  // node for selection, most frequently when a triple click causes an entire
  // range of text to be selected, including non-text nodes. This can cause
  // inconsistencies in how the selection is handled. e.g. the focus node can
  // be before the anchor node and set to a non-text node, which can cause
  // page_handler_->OnSelectionChange to be incorrectly triggered, resulting
  // in a failing DCHECK. Therefore, return early if this happens. This check
  // does not apply to pdfs.
  if (!IsPdf() && (!focus_node->IsText() || !anchor_node->IsText())) {
    return;
  }

  // If the selection change matches the tree's selection, this means it was
  // set by the controller. Javascript selections set by the controller are
  // always forward selections. This means the anchor node always comes before
  // the focus node.
  if (anchor_node_id == model_.start_node_id() &&
      anchor_offset == model_.start_offset() &&
      focus_node_id == model_.end_node_id() &&
      focus_offset == model_.end_offset()) {
    return;
  }

  // Don't resend a selection that may still be in flight, e.g. when a
  // translated PDF's side panel sends the same blocks on every selection
  // change while the user drags within them. The main page doesn't report a
  // selection that doesn't change, so each repeat would leave an unprocessed
  // selection behind, which stops the next main page selection from being
  // drawn in the side panel (see PostProcessSelection()).
  const SelectionRequest request{anchor_node_id, anchor_offset, focus_node_id,
                                 focus_offset};
  if (model_.unprocessed_selections_from_reading_mode() > 0 &&
      last_selection_request_ == request) {
    return;
  }
  last_selection_request_ = request;

  model_.increment_selections_from_reading_mode();
  page_handler_->OnSelectionChange(
      model_.active_tree_id(), anchor_node_id, anchor_offset, focus_node_id,
      focus_offset,
      base::BindOnce(&ReadAnythingAppController::OnSelectionRequestHandled,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ReadAnythingAppController::OnCollapseSelection() {
  // Nothing to collapse unless a side panel selection is still pending. This
  // drops collapses from the side panel clearing or redrawing its selection.
  // PDFs also need the model's selection to set an empty one below.
  if (!model_.has_selection() &&
      (IsPdf() || model_.unprocessed_selections_from_reading_mode() == 0)) {
    return;
  }
  // Until mapping finishes, Readability content has no node IDs, so every side
  // panel selection change arrives as a collapse.
  if (model_.is_readability_mapping_in_progress()) {
    return;
  }

  model_.increment_selections_from_reading_mode();
  // The collapse replaces the last selection request, so selecting it again
  // sends it again.
  last_selection_request_.reset();
  auto callback =
      base::BindOnce(&ReadAnythingAppController::OnSelectionRequestHandled,
                     weak_ptr_factory_.GetWeakPtr());
  if (IsPdf()) {
    // CollapseSelection does nothing in pdfs, so just set an empty selection
    // instead.
    page_handler_->OnSelectionChange(
        model_.active_tree_id(), model_.start_node_id(), model_.start_offset(),
        model_.start_node_id(), model_.start_offset(), std::move(callback));
  } else {
    page_handler_->OnCollapseSelection(std::move(callback));
  }
}

void ReadAnythingAppController::OnSelectionRequestHandled(bool applied) {
  // A dropped request produces no selection event. A user selection on the
  // main page may have already reset the count.
  if (!applied && model_.unprocessed_selections_from_reading_mode() > 0) {
    model_.decrement_selections_from_reading_mode();
  }
}

void ReadAnythingAppController::SetLanguageForTesting(
    const std::string& language_code) {
  SetLanguageCode(language_code);
}

void ReadAnythingAppController::SetLanguageCode(const std::string& code) {
  if (code.empty()) {
    model_.set_requires_tree_lang(true);
    return;
  }
  std::string base_lang = std::string(language::ExtractBaseLanguage(code));
  model_.SetBaseLanguageCode(base_lang);

  ExecuteJavaScript("chrome.readingMode.languageChanged();");
}

#if BUILDFLAG(IS_CHROMEOS)
void ReadAnythingAppController::OnDeviceLocked() {
  if (read_aloud_model_.speech_playing()) {
    read_aloud_model_.LogSpeechStop(
        ReadAloudAppModel::ReadAloudStopSource::kLockChromeosDevice);
  }

  RecordSessionMetricsIfShown();
  // Signal to the WebUI that the device has been locked. We'll only receive
  // this callback on ChromeOS.
  ExecuteJavaScript("chrome.readingMode.onLockScreen();");
}
#else
void ReadAnythingAppController::OnTtsEngineInstalled() {
  VLOG(1) << "OnTtsEngineInstalled";
  ExecuteJavaScript("chrome.readingMode.onTtsEngineInstalled()");
}
#endif

void ReadAnythingAppController::OnReadingModeHidden(
    bool tab_active,
    read_anything::mojom::ReadAnythingPresentationState presentation_state) {
  page_handler_->AckReadingModeHidden();
  // Record the session's metrics, unless Reading Mode was never shown (e.g.
  // closed while its host was still loading). Then mark it hidden before
  // ReadingModeWillClose() stops speech, so that the speech-stop callback
  // doesn't distill or process queued updates while Reading Mode closes.
  RecordSessionMetricsIfShown();
  model_.set_is_shown(false);

  // If the tab is not active but RM is hidden, then the tab was switched and
  // speech was not stopped. If the tab is still active and RM is hidden, then
  // RM was closed, so log the speech stopped.
  if (tab_active) {
    // Only stop awaiting translation when RM is actually closed. A pending
    // translation still starts after switching tabs and returning, so keep the
    // content behind the loading screen until then.
    SetTranslationState(ReadAnythingAppModel::TranslationState::kNone);
    ReadingModeWillClose();
    if (read_aloud_model_.speech_playing()) {
      read_aloud_model_.LogSpeechStop(
          ReadAloudAppModel::ReadAloudStopSource::kCloseReadingMode);
    }
  }

  // Apply the new state last, so that the session metrics above still see the
  // host that was hidden (e.g. for PageDuration's view mode).
  ApplyPresentationState(presentation_state);
}

void ReadAnythingAppController::OnReadingModeShown(
    read_anything::mojom::ReadAnythingOpenTrigger open_trigger,
    read_anything::mojom::ReadAnythingPresentationState presentation_state) {
  ApplyPresentationState(presentation_state);
  model_.set_is_shown(true);

  // Readability's content can be drawn while Reading Mode is hidden (see
  // UpdateContent()), so record its status now.
  if (model_.is_readability_next_distillation_method() &&
      model_.readability_content_drawn()) {
    RecordDistillationStatus(
        read_anything::mojom::DistillationStatus::kSuccess);
  }

  // The renderer process continues when reading mode is hidden, so the WebUI
  // still considers its Line Focus session active and will not start a new one
  // when Reading Mode is reopened. Since the previous session was logged and
  // reset on hide, start a new session here if Line Focus is still on.
  if (IsLineFocusOn() && !model_.line_focus_session_start_time().has_value()) {
    StartLineFocusSession();
  }

  ApplyOpenTrigger(open_trigger);

  // Process the updates that arrived while hidden, after the open trigger
  // applied (e.g. to wait for a translation before drawing). When opening in
  // the immersive overlay, a pending selection is processed even if there's
  // content.
  ProcessPendingUpdatesIfAllowed(
      /*allow_selection_updates=*/model_.active_presentation_state() ==
      read_anything::mojom::ReadAnythingPresentationState::kInImmersiveOverlay);

  // A Screen2x page that hasn't distilled yet (e.g. it's still loading)
  // starts its status delay now, rather than when it distills. There's no
  // status to record for a page whose tree is gone.
  if (!model_.is_readability_next_distillation_method() &&
      model_.active_tree_id() != ui::AXTreeIDUnknown() &&
      model_.distillation_state() ==
          read_anything::mojom::ReadAnythingDistillationState::
              kDistillationInProgress) {
    MaybeStartDistillationStatusTimer();
  }

  // A PDF announced while hidden may not have any accessibility updates yet,
  // and its debounce may have finished while hidden. Restart the debounce, as
  // when a PDF is announced while shown, so that the empty state only shows
  // if no updates arrive before it finishes.
  if (IsPdf() && !model_.ContainsActiveTree() &&
      model_.distillation_state() ==
          read_anything::mojom::ReadAnythingDistillationState::
              kDistillationInProgress &&
      !pdf_draw_debouncer_->IsRunning()) {
    pdf_draw_debouncer_->Reset();
  }

  if (ax_tree_ready_for_current_active_tree_measured_) {
    MaybeLogAXTreeReady();
  }
}

void ReadAnythingAppController::OnPresentationTransitioned(
    read_anything::mojom::ReadAnythingOpenTrigger open_trigger,
    read_anything::mojom::ReadAnythingPresentationState presentation_state) {
  // The session continues in the other presentation, so record the page
  // duration so far for the presentation it leaves, and keep timing for the
  // new one. LogPageDuration() reads the presentation, so do this before
  // applying the new one.
  if (model_.page_start_time().has_value() &&
      model_.active_presentation_state() != presentation_state) {
    LogPageDuration();
    model_.set_page_start_time(base::TimeTicks::Now());
  }
  ApplyPresentationState(presentation_state);
  ApplyOpenTrigger(open_trigger);
  // The overlay pauses updates while it has content and the side panel
  // doesn't, so moving to the side panel processes the updates the overlay
  // paused.
  ProcessPendingUpdatesIfAllowed();
}

void ReadAnythingAppController::ApplyOpenTrigger(
    read_anything::mojom::ReadAnythingOpenTrigger open_trigger) {
  if (open_trigger == read_anything::mojom::ReadAnythingOpenTrigger::
                          kListenToThisPageContextMenu) {
    ExecuteJavaScript("chrome.readingMode.setPlayOnOpen(true);");
  }

  // Reading mode is opened with this trigger right after a PDF translation is
  // requested, and the translation is dispatched once the content is
  // distilled. Keep the content behind the loading screen until it's
  // translated so the user doesn't see the untranslated text first.
  if (open_trigger ==
          read_anything::mojom::ReadAnythingOpenTrigger::kPdfTranslation &&
      IsTranslatePdfEnabled() && !model_.is_content_translated()) {
    SetTranslationState(ReadAnythingAppModel::TranslationState::kAwaiting);
  }
}

void ReadAnythingAppController::OnSpeechEngineFirstStall() {
  DUMP_WILL_BE_CHECK(false) << "Speech engine stalled after 10 seconds";
}

void ReadAnythingAppController::OnSpeechEngineStalled() {
  DUMP_WILL_BE_CHECK(false) << "Speech engine stalled after recovery timeout";
  page_handler_->OnSpeechEngineStalled();
}

void ReadAnythingAppController::OnTabWillDetach() {
  // A side panel closes, and reports that it's hidden, before its tab
  // detaches, so this only records metrics for an immersive overlay that's
  // still shown (e.g. a tab dragged to a new window).
  RecordSessionMetricsIfShown();
  model_.set_is_shown(false);
  if (read_aloud_model_.speech_playing()) {
    read_aloud_model_.LogSpeechStop(
        ReadAloudAppModel::ReadAloudStopSource::kCloseTabOrWindow);
    ReadingModeWillClose();
  }

  // The browser doesn't send a presentation state when the tab detaches, so
  // mark Reading Mode inactive after recording the session metrics above.
  ApplyPresentationState(
      read_anything::mojom::ReadAnythingPresentationState::kInactive);
}

void ReadAnythingAppController::ReadingModeWillClose() {
  ExecuteJavaScript("chrome.readingMode.readingModeWillClose();");
}

void ReadAnythingAppController::CloseUI() {
  page_handler_->CloseUI();
}

void ReadAnythingAppController::TogglePresentation() {
  page_handler_->TogglePresentation();
}

void ReadAnythingAppController::OnTabMuteStateChange(bool muted) {
  ExecuteJavaScript("chrome.readingMode.onTabMuteStateChange(" +
                    base::ToString(muted) + ")");
}

void ReadAnythingAppController::OnTranslationStateChanged(bool is_translated) {
  // The browser only sends the translation state when PDF translation is
  // enabled. See ReadAnythingTranslateObserver::ObserveTranslationState().
  CHECK(IsTranslatePdfEnabled());
  model_.set_is_content_translated(is_translated);
  if (is_translated) {
    model_.set_translation_state(ReadAnythingAppModel::TranslationState::kNone);
  }
  // Notify once, after both are updated, so the WebUI always reads a
  // consistent pair.
  ExecuteJavaScript("chrome.readingMode.onTranslationStateChanged?.();");
}

void ReadAnythingAppController::OnTranslationFailed() {
  // The browser only reports translation failures when PDF translation is
  // enabled. See ReadAnythingTranslateObserver::OnPageTranslated().
  CHECK(IsTranslatePdfEnabled());
  // Only a translation that reading mode was opened for, and is still waiting
  // for, replaces the content. If another translation of the tab fails, the
  // untranslated content is still shown as usual.
  if (model_.translation_state() !=
      ReadAnythingAppModel::TranslationState::kAwaiting) {
    return;
  }
  // Show the translation empty state instead of the untranslated content
  // until it's translated or the user makes a selection.
  SetTranslationState(ReadAnythingAppModel::TranslationState::kFailed);
}

void ReadAnythingAppController::SetTranslationState(
    ReadAnythingAppModel::TranslationState state) {
  if (model_.translation_state() == state) {
    return;
  }
  model_.set_translation_state(state);
  // The WebUI may not have registered its handler yet if this happens very
  // early; in that case it reads `translationState` when it draws.
  ExecuteJavaScript("chrome.readingMode.onTranslationStateChanged?.();");
}

int ReadAnythingAppController::GetTranslationState() const {
  return static_cast<int>(model_.translation_state());
}

void ReadAnythingAppController::SetDefaultLanguageCode(
    const std::string& code) {
  std::string default_lang = std::string(language::ExtractBaseLanguage(code));
  // If the default language code is empty, continue to use the default
  // language code, as defined by ReadAnythingAppModel, currently 'en'
  if (default_lang.length() > 0) {
    read_aloud_model_.set_default_language_code(default_lang);
  }
}

void ReadAnythingAppController::ShouldShowUI() {
  page_handler_factory_->ShouldShowUI();
}

void ReadAnythingAppController::OnIsSpeechActiveChanged(bool is_speech_active) {
  // Don't send event updates if the speech playing state hasn't actually
  // changed. This can get triggered incorrectly when changing pages.
  if (read_aloud_model_.speech_playing() == is_speech_active) {
    return;
  }
  if (is_speech_active) {
    read_aloud_model_.LogPlaybackContext(
        model_.active_presentation_state() ==
                read_anything::mojom::ReadAnythingPresentationState::
                    kInImmersiveOverlay
            ? ReadAloudAppModel::ReadAnythingPlaybackContext::kImmersive
            : ReadAloudAppModel::ReadAnythingPlaybackContext::kSidePanel);
  }

  read_aloud_model_.SetSpeechPlaying(is_speech_active);

  // If speech was just stopped, we can now process any updates that were
  // queued while speech was playing if there are no other factors blocking
  // processing
  ProcessPendingUpdatesIfAllowed();
}

void ReadAnythingAppController::OnIsAudioCurrentlyPlayingChanged(
    bool is_audio_currently_playing) {
  if (read_aloud_model_.audio_currently_playing() ==
      is_audio_currently_playing) {
    return;
  }
  read_aloud_model_.SetAudioCurrentlyPlaying(is_audio_currently_playing);
  page_handler_->OnReadAloudAudioStateChange(is_audio_currently_playing);
}

void ReadAnythingAppController::OnAiPlaybackStateChanged(bool enabled) {
  page_handler_->OnAiPlaybackStateChanged(enabled);
}

void ReadAnythingAppController::SendAiPlaybackFeedback(
    bool is_positive,
    const std::vector<std::string>& reasons) {
  if (!IsReadAnythingReadAloudExperimentalPlaybackUiEnabled()) {
    return;
  }
  if (is_positive) {
    page_handler_->OnAiPlaybackFeedback(
        read_anything::mojom::AiPlaybackFeedback::NewPositive({}));
    return;
  }
  using MojoReasons = read_anything::mojom::AiPlaybackNegativeFeedbackReasons;
  // LINT.IfChange(AiPlaybackNegativeFeedbackReason)
  auto mojo_reasons =
      MojoReasons::New(std::ranges::contains(reasons, "not-factually-correct"),
                       std::ranges::contains(reasons, "bad-voice"),
                       std::ranges::contains(reasons, "not-engaging"),
                       std::ranges::contains(reasons, "offensive-content"),
                       std::ranges::contains(reasons, "technical-issue"));
  // LINT.ThenChange(
  //     //chrome/browser/resources/side_panel/read_anything/read_aloud/ai_feedback_dialog.ts:AiNegativeFeedbackReason,
  //     //chrome/common/read_anything/read_anything.mojom:AiPlaybackNegativeFeedbackReasons
  // )
  if (*mojo_reasons == MojoReasons()) {
    return;
  }
  page_handler_->OnAiPlaybackFeedback(
      read_anything::mojom::AiPlaybackFeedback::NewNegative(
          std::move(mojo_reasons)));
}

void ReadAnythingAppController::IncrementMetricCount(
    const std::string& metric) {
  read_aloud_model_.IncrementMetric(metric);
}

void ReadAnythingAppController::LogSpeechStop(int source) {
  // Don't log speech stopping while Reading Mode isn't shown, e.g. as it
  // hides. That case is logged separately.
  if (!model_.is_shown()) {
    return;
  }

  if (const auto maybe_enum =
          ToEnum<ReadAloudAppModel::ReadAloudStopSource>(source)) {
    read_aloud_model_.LogSpeechStop(maybe_enum.value());
  }
}

void ReadAnythingAppController::RecordSessionMetricsIfShown() {
  // TODO(crbug.com/580978096): Words heard while hidden (e.g. in a
  // backgrounded side panel tab that keeps speaking) are dropped if the tab
  // closes, or aren't recorded for that page if it navigates, before Reading
  // Mode is shown again.
  if (!model_.is_shown()) {
    return;
  }

  // Ensure distillation metrics are logged if reading mode closes prematurely.
  if (distillation_status_logging_delay_timer_.IsRunning()) {
    distillation_status_logging_delay_timer_.Stop();
    RecordScreen2xDistillationStatus();
  }

  LogPageDuration();
  LogLineFocusSession();
  RecordNumSelections();
  RecordEstimatedWordsHeard();
  RecordEstimatedWordsSeen();
  read_aloud_model_.ResetAndLogSingleSampleMetrics();
}

void ReadAnythingAppController::StartLineFocusSession() {
  model_.set_line_focus_session_start_time(base::TimeTicks::Now());
}

void ReadAnythingAppController::LogLineFocusSession() {
  if (model_.line_focus_session_start_time().has_value()) {
    base::UmaHistogramLongTimes(
        "Accessibility.ReadAnything.LineFocusSessionLength",
        base::TimeTicks::Now() -
            model_.line_focus_session_start_time().value());
    base::UmaHistogramCounts1M(
        "Accessibility.ReadAnything.LineFocusSessionMouseDistance",
        model_.line_focus_mouse_distance());
    base::UmaHistogramCounts1M(
        "Accessibility.ReadAnything.LineFocusSessionScrollDistance",
        model_.line_focus_scroll_distance());
    base::UmaHistogramCounts100000(
        "Accessibility.ReadAnything.LineFocusSessionKeyboardLines",
        model_.line_focus_keyboard_lines());
    base::UmaHistogramCounts100000(
        "Accessibility.ReadAnything.LineFocusSessionSpeechLines",
        model_.line_focus_speech_lines());
    model_.ResetLineFocusSession();
  }
}

void ReadAnythingAppController::LogPageDuration() {
  if (!model_.page_start_time().has_value()) {
    return;
  }

  base::TimeDelta duration =
      base::TimeTicks::Now() - model_.page_start_time().value();
  model_.set_page_start_time(std::nullopt);
  std::string page_type = IsPdf() ? "Pdf" : "WebPage";
  std::string view_mode =
      (model_.active_presentation_state() ==
       read_anything::mojom::ReadAnythingPresentationState::kInImmersiveOverlay)
          ? "FullPage"
          : "SidePanel";
  std::string histogram_name =
      absl::StrFormat("Accessibility.ReadAnything.PageDuration.%sIn%s",
                      page_type.c_str(), view_mode.c_str());
  base::UmaHistogramCustomTimes(histogram_name, duration, base::Seconds(1),
                                base::Hours(24), /*buckets=*/100);
}

void ReadAnythingAppController::AddLineFocusScrollDistance(int distance) {
  model_.set_line_focus_scroll_distance(model_.line_focus_scroll_distance() +
                                        distance);
}

void ReadAnythingAppController::AddLineFocusMouseDistance(int distance) {
  model_.set_line_focus_mouse_distance(model_.line_focus_mouse_distance() +
                                       distance);
}

void ReadAnythingAppController::IncrementLineFocusKeyboardLines() {
  model_.set_line_focus_keyboard_lines(model_.line_focus_keyboard_lines() + 1);
}

void ReadAnythingAppController::IncrementLineFocusSpeechLines() {
  model_.set_line_focus_speech_lines(model_.line_focus_speech_lines() + 1);
}

void ReadAnythingAppController::OnUrlInformationSet() {
  read_aloud_model_.LogSpeechStop(
      model_.IsReload() ? ReadAloudAppModel::ReadAloudStopSource::kReloadPage
                        : ReadAloudAppModel::ReadAloudStopSource::kChangePage);
}

void ReadAnythingAppController::UpdateDependencyParserModel(
    base::File model_file) {
  read_aloud_model_.GetDependencyParserModel()
      .AsyncCall(&DependencyParserModel::UpdateWithFile)
      .WithArgs(std::move(model_file));
}

void ReadAnythingAppController::RequestPhraseBoundaries(
    int request_id,
    const std::vector<std::u16string>& sentences) {
  if (!features::IsReadAnythingReadAloudPhraseHighlightingEnabled() ||
      sentences.empty()) {
    return;
  }

  // If the model isn't available yet, this returns an empty list of
  // boundaries for each sentence.
  read_aloud_model_.GetDependencyParserModel()
      .AsyncCall(&DependencyParserModel::GetPhraseBoundariesForSentences)
      .WithArgs(sentences)
      .Then(
          base::BindOnce(&ReadAnythingAppController::OnPhraseBoundariesComputed,
                         weak_ptr_factory_.GetWeakPtr(), request_id));
}

void ReadAnythingAppController::OnPhraseBoundariesComputed(
    int request_id,
    std::vector<std::vector<int>> boundaries) {
  base::ListValue boundaries_list;
  boundaries_list.reserve(boundaries.size());
  for (const std::vector<int>& sentence_boundaries : boundaries) {
    base::ListValue sentence_list;
    sentence_list.reserve(sentence_boundaries.size());
    for (int boundary : sentence_boundaries) {
      sentence_list.Append(boundary);
    }
    boundaries_list.Append(std::move(sentence_list));
  }

  std::optional<std::string> json = base::WriteJson(boundaries_list);
  if (!json) {
    return;
  }
  ExecuteJavaScript("chrome.readingMode.onPhraseBoundariesReady(" +
                    base::NumberToString(request_id) + ", " + *json + ");");
}

base::SequenceBound<DependencyParserModel>&
ReadAnythingAppController::GetDependencyParserModelForTesting() {
  return read_aloud_model_.GetDependencyParserModel();
}

void ReadAnythingAppController::OnTreeAdded(ui::AXTree* tree) {
  auto observation =
      std::make_unique<base::ScopedObservation<ui::AXTree, ui::AXTreeObserver>>(
          this);
  observation->Observe(tree);
  tree_observers_.push_back(std::move(observation));
}

void ReadAnythingAppController::OnTreeRemoved(ui::AXTree* tree) {
  auto it = std::ranges::find_if(tree_observers_,
                                 [tree](const auto& observation) -> bool {
                                   return observation->GetSource() == tree;
                                 });
  if (it != tree_observers_.end()) {
    tree_observers_.erase(it);
  }
}

std::string ReadAnythingAppController::GetReadabilityTitle() const {
  return model_.readability_title();
}

std::string ReadAnythingAppController::GetReadabilityContentHtml() const {
  return model_.readability_content_html();
}

v8::Local<v8::Value> ReadAnythingAppController::GetReadabilityAnchors() const {
  v8::Isolate* isolate = v8::Isolate::GetCurrent();
  if (!IsReadabilityEnabled() || !isolate) {
    return v8::Undefined(isolate);
  }

  v8::EscapableHandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = isolate->GetCurrentContext();
  if (context.IsEmpty()) {
    return v8::Undefined(isolate);
  }

  v8::Local<v8::Object> result_obj = v8::Object::New(isolate);
  auto anchors = model_.ax_tree_anchors();

  for (const auto& [url, link_data_list] : anchors) {
    v8::Local<v8::Array> v8_array =
        v8::Array::New(isolate, static_cast<int>(link_data_list.size()));
    for (size_t i = 0; i < link_data_list.size(); ++i) {
      const auto& data = link_data_list[i];
      v8::Local<v8::Object> link_obj = v8::Object::New(isolate);
      gin::Dictionary link_dict(isolate, link_obj);
      link_dict.Set("axId", data.id);

      if (!data.html_id.empty()) {
        link_dict.Set("htmlId", data.html_id);
      }
      if (!data.target.empty()) {
        link_dict.Set("target", data.target);
      }
      if (!data.title.empty()) {
        link_dict.Set("title", data.title);
      }
      if (!data.name.empty()) {
        link_dict.Set("text", data.name);
      }
      if (!data.text_before.empty()) {
        link_dict.Set("textBefore", data.text_before);
      }
      if (!data.text_after.empty()) {
        link_dict.Set("textAfter", data.text_after);
      }

      v8_array->Set(context, static_cast<uint32_t>(i), link_obj).Check();
    }
    result_obj->Set(context, gin::StringToV8(isolate, url), v8_array).Check();
  }

  return handle_scope.Escape(result_obj);
}

void ReadAnythingAppController::UpdateContent(const std::string& title,
                                              const std::string& content) {
  if (!features::IsReadAnythingWithReadabilityEnabled()) {
    return;
  }

  model_.set_readability_title(title);
  model_.set_readability_content_html(content);

  // If readability distillation returns empty content, consider distillation as
  // failure and default to Screen2X distillation.
  if (model_.readability_content_html().empty()) {
    // Immediately attempt distillation. If there's not yet an active tree,
    // distillation will be attempted after the event processes. However,
    // attempting distillation immediately will allow distillation failures
    // to register.
    model_.FallbackToScreen2x();
    DistillNewTree();
    return;
  }

  // If speech is playing, don't redraw and disrupt speech. The app will
  // re-distill once speech pauses.
  // TODO(b/550352614): Refactor this to use IsUpdateProcessingPaused() and set
  // the state to kDistillationWithContent, bringing Readability into parity
  // with Screen2x distillation PostProcessing. This needs to have it's own test
  // to check that the state is set correctly and the pending distillations are
  // executed.
  if (features::IsReadAnythingImprovedUiEnabled() &&
      read_aloud_model_.speech_playing()) {
    if (features::IsReadAnythingDistillerRefactorEnabled()) {
      SetDistillationState(read_anything::mojom::ReadAnythingDistillationState::
                               kDistillationWithContent);
    }
    model_.set_requires_readability_distillation(true);
    VLOG(1) << "Distillation terminated because speech is playing";
    return;
  }

  model_.set_readability_distillation_complete_for_current_tree(true);

  // Set the next distillation method to Readability now that distillation
  // succeeded. `DrawReadabilityContent()` will update the active method.
  model_.set_next_distillation_method(
      ReadAnythingAppModel::DistillationMethod::kReadability);
  // Readability replaces any Screen2x work still pending for this page (e.g.
  // a redraw after typing that came due while hidden, or a distillation after
  // an earlier fallback), so clear it. ProcessModelUpdates() DCHECKs that
  // these flags are unset for Readability.
  model_.set_requires_distillation(false);
  model_.reset_redraw_required();
  model_.set_reset_draw_timer(false);
  model_.set_reset_distillation_delay_timer(false);
  post_user_entry_draw_timer_->Stop();
  model_.set_readability_content_drawn(true);

  // Exit selection mode so the newly distilled article is displayed.
  if (IsInSelectionMode()) {
    model_.ResetSelection();
  }
  DrawReadabilityContent();

  // If the WebUI found no visible text in the Readability content, it has
  // already fallen back to Screen2x via `OnNoTextContent()`. Don't process
  // selections or log a successful Readability distillation in that case.
  if (!model_.is_readability_next_distillation_method()) {
    return;
  }

  if (features::IsReadAnythingDistillerRefactorEnabled()) {
    SetDistillationState(read_anything::mojom::ReadAnythingDistillationState::
                             kDistillationWithContent);
  }

  if (!IsUpdateProcessingPaused() && model_.ContainsActiveTree()) {
    PostProcessSelection();
  }

  // Record a successful Readability distillation if Reading Mode is shown.
  // Otherwise, it's recorded once Reading Mode is shown. See
  // OnReadingModeShown().
  if (model_.is_shown()) {
    RecordDistillationStatus(
        read_anything::mojom::DistillationStatus::kSuccess);
  }
}

void ReadAnythingAppController::OnReadabilityDistillationStateChanged(
    read_anything::mojom::ReadAnythingDistillationState new_state) {
  // Readability distillation happens in the browser
  // (ReadAnythingUntrustedPageHandler). This notification triggers a
  // "ping-pong" flow to keep logic synchronized: it updates the renderer's
  // model, which then circles back to the ReadAnythingUntrustedPageHandler to
  // update the distillation state in the ReadAnythingController.
  SetDistillationState(new_state);
}

void ReadAnythingAppController::OnMainFrameSameDocumentNavigation(
    const GURL& url) {
  std::string script =
      base::StrCat({"chrome.readingMode.onMainFrameSameDocumentNavigation(",
                    base::GetQuotedJSONString(url.spec()), ");"});
  ExecuteJavaScript(script);
}

void ReadAnythingAppController::ApplyAccessibilityUpdatesForReadability(
    const ui::AXTreeID& tree_id,
    const std::vector<ui::AXTreeUpdate>& updates,
    const std::vector<ui::AXEvent>& events) {
  model_.ApplyAccessibilityUpdates(
      tree_id, const_cast<std::vector<ui::AXTreeUpdate>&>(updates),
      const_cast<std::vector<ui::AXEvent>&>(events));
  // If the tree is not ready, ProcessAXTreeAnchors and MapRenderedTextToTree
  // will do an early return and wait for the next update until they are able to
  // process the tree.
  bool didProcessAnchors = model_.ProcessAXTreeAnchors();
  if (didProcessAnchors) {
    ExecuteJavaScript("chrome.readingMode.onAnchorsReadyForReadability();");
  }

  // Ignore updates from non-active trees.
  if (tree_id != model_.active_tree_id()) {
    return;
  }

  // If there's been a selection on the main page, the selection should be
  // processed so that Immersive can open to the correctly selected text.
  if (!read_aloud_model_.speech_playing() &&
      model_.requires_post_process_selection()) {
    // If the Readability text hasn't been mapped to the AXTree yet, the model
    // will keep the selection pending until mapping completes.
    PostProcessSelection();
  }

  // Only attempt mapping when the tree changes or loading finishes (as
  // kLoadComplete may arrive with an empty `updates` list).
  if (!updates.empty() || model_.page_finished_loading()) {
    MaybeMapRenderedTextToTree();
  }
}

void ReadAnythingAppController::OnRenderedTextBlocksAvailable(
    const std::vector<std::u16string>& blocks) {
  if (!rendered_text_blocks_ready_recorded_) {
    DCHECK(!active_tree_changed_start_time_.is_null());
    base::TimeDelta elapsed_time =
        base::TimeTicks::Now() - active_tree_changed_start_time_;
    base::UmaHistogramLongTimes(
        "Accessibility.ReadAnything."
        "TimeFromActiveAXTreeIDChangedToRenderedTextBlocks",
        elapsed_time);
    rendered_text_blocks_ready_recorded_ = true;
  }

  if (!IsReadabilityEnabled()) {
    return;
  }
  model_.set_readability_text_blocks(blocks);
  model_.set_should_map_rendered_text_to_tree_for_readability(true);

  // Check if we should perform text mapping for readability text selection.
  MaybeMapRenderedTextToTree();
}

void ReadAnythingAppController::MaybeMapRenderedTextToTree() {
  if (!IsReadabilityEnabled()) {
    return;
  }

  // Only attempt mapping if we have text blocks from the WebUI.
  if (model_.readability_text_blocks().empty() ||
      !model_.should_map_rendered_text_to_tree_for_readability()) {
    return;
  }

  const ui::AXSerializableTree* tree = model_.GetValidActiveTree();
  if (!tree) {
    return;
  }

  base::expected<ReadAnythingTextAligner::TextToAXMap,
                 ReadAnythingTextAligner::AlignmentError>
      text_to_ax_map = ReadAnythingTextAligner::MapRenderedTextToTree(
          model_.readability_text_blocks(), *tree,
          model_.page_finished_loading() || tree->data().loaded);

  // Not enough text matched yet. Try again on the next tree update.
  if (!text_to_ax_map.has_value() &&
      text_to_ax_map.error() ==
          ReadAnythingTextAligner::AlignmentError::kLowMatchRate) {
    return;
  }

  // Mapping is finished, either with a result or because the loaded page has
  // no text. Stop retrying.
  model_.set_is_readability_mapping_in_progress(false);
  model_.set_should_map_rendered_text_to_tree_for_readability(false);
  if (!text_to_ax_map.has_value()) {
    return;
  }

  model_.SetTextToAXMap(std::move(text_to_ax_map.value()));
  ExecuteJavaScript("chrome.readingMode.onRenderedTextMappingReady();");

  // Process any selection that was deferred while text mapping was still in
  // progress.
  if (model_.requires_post_process_selection() &&
      !read_aloud_model_.speech_playing()) {
    PostProcessSelection();
  }
}

v8::Local<v8::Value> ReadAnythingAppController::GetAXMapping(int index) {
  v8::Isolate* isolate = v8::Isolate::GetCurrent();
  if (!IsReadabilityEnabled() || !isolate) {
    return v8::Undefined(isolate);
  }

  v8::EscapableHandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = isolate->GetCurrentContext();
  if (context.IsEmpty()) {
    return v8::Undefined(isolate);
  }

  // Retrieve the mapping segments from the model for the given block index.
  // A single Readability block can map to multiple AXNodes (e.g. if it contains
  // inline links).
  std::vector<ReadAnythingTextAligner::MappingSegment> segments =
      model_.GetAXMapping(static_cast<size_t>(index));

  v8::Local<v8::Array> v8_segments =
      v8::Array::New(isolate, static_cast<int>(segments.size()));

  for (size_t i = 0; i < segments.size(); ++i) {
    const auto& segment = segments[i];

    // Create a V8 object for this segment and populate it with the source
    // AXNode ID and the start/end character offsets within the distilled block.
    v8::Local<v8::Object> segment_obj = v8::Object::New(isolate);
    gin::Dictionary segment_dict(isolate, segment_obj);
    segment_dict.Set("axNodeId", segment.id);
    segment_dict.Set("start", segment.start);
    segment_dict.Set("end", segment.end);
    segment_dict.Set("axNodeOffset", segment.ax_node_offset);
    v8_segments->Set(context, static_cast<uint32_t>(i), segment_obj).Check();
  }

  return handle_scope.Escape(v8_segments);
}

void ReadAnythingAppController::AttemptLogEarlySelection(bool from_side_panel) {
  if (model_.has_logged_early_selection() ||
      !model_.is_readability_mapping_in_progress() || !IsReadabilityEnabled()) {
    return;
  }
  model_.set_has_logged_early_selection(true);

  base::UmaHistogramEnumeration(
      ReadAnythingAppModel::kEarlySelectionHistogramName,
      from_side_panel
          ? ReadAnythingAppModel::EarlySelection::kSidePanelSelection
          : ReadAnythingAppModel::EarlySelection::kMainPanelSelection);
}
