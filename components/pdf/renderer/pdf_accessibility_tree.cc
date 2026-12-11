// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/pdf/renderer/pdf_accessibility_tree.h"

#include <stdint.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "components/pdf/renderer/pdf_accessibility_metrics.h"
#include "components/pdf/renderer/pdf_accessibility_tree_builder.h"
#include "components/pdf/renderer/pdf_ax_action_target.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/renderer/render_accessibility.h"
#include "content/public/renderer/render_frame.h"
#include "content/public/renderer/render_thread.h"
#include "pdf/page_character_index.h"
#include "pdf/pdf_accessibility_action_handler.h"
#include "pdf/pdf_accessibility_image_fetcher.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_registry.h"
#include "third_party/blink/public/web/web_document.h"
#include "third_party/blink/public/web/web_element.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_plugin_container.h"
#include "third_party/icu/source/common/unicode/uchar.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/ax_tree_update.h"
#include "ui/accessibility/null_ax_action_target.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/transform.h"

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
#include "ui/strings/grit/auto_image_annotation_strings.h"
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)

namespace pdf {

namespace {

// Maximum width or height (in pixels) for bitmaps returned by
// GetImageForNode(). Caps the memory sent over IPC per image while keeping
// good resolution for Reading Mode.
constexpr uint32_t kMaxImageDimension = 4096;

// Returns the character offset within the text run if `page_char_index` falls
// within [start_char_index, start_char_index + len], or std::nullopt otherwise.
//
// For the beginning of the selection, chooses the node containing the indexed
// char (half-open range [start, start + len)).
// For the end of the selection, `page_char_index` is exclusive (the index of
// the last character selected + 1). If the selection ends on a node boundary
// (that is, all the text of a single node is selected and none after that), `<=
// ` ensures the selection endpoint is attributed to this node rather than the
// following node that `page_char_index` technically points to.
std::optional<uint32_t> GetCharOffsetInRun(bool end_of_selection,
                                           uint32_t page_char_index,
                                           uint32_t start_char_index,
                                           uint32_t len) {
  if (page_char_index < start_char_index) {
    return std::nullopt;
  }
  uint32_t page_char_offset = page_char_index - start_char_index;
  bool contained =
      end_of_selection ? (page_char_offset <= len) : (page_char_offset < len);
  if (!contained) {
    return std::nullopt;
  }
  return std::min(page_char_offset, len);
}

// Delay before loading all the PDF content into the accessibility tree and
// resetting the banner and status nodes in an accessibility tree.
constexpr base::TimeDelta kDelayBeforeResettingStatusNode = base::Seconds(1);

enum class AttributeUpdateType {
  kRemove = 0,
  kAdd,
};

template <typename T>
bool CompareTextRuns(const T& a, const T& b) {
  return a.text_run_index < b.text_run_index;
}

template <typename T>
bool CompareTextRunsWithRange(const T& a, const T& b) {
  return a.text_range.index < b.text_range.index;
}

std::unique_ptr<ui::AXNodeData> CreateNode(ax::mojom::Role role,
                                           ax::mojom::Restriction restriction,
                                           ui::AXNodeID id) {
  auto node = std::make_unique<ui::AXNodeData>();
  node->id = id;
  node->role = role;
  node->SetRestriction(restriction);

  return node;
}

void UpdateStatusNodeLiveRegionAttributes(ui::AXNodeData* node,
                                          AttributeUpdateType update_type) {
  CHECK(node);
  switch (update_type) {
    case AttributeUpdateType::kAdd:
      // Encode ARIA live region attributes including aria-atomic, aria-status,
      // and aria-relevant to define aria-live="polite" for this status node.
      node->AddBoolAttribute(ax::mojom::BoolAttribute::kLiveAtomic, true);
      node->AddStringAttribute(ax::mojom::StringAttribute::kLiveStatus,
                               "polite");
      node->AddStringAttribute(ax::mojom::StringAttribute::kLiveRelevant,
                               "additions text");
      // The status node is the root of live region. Use `kContainerLive*`
      // attributes to define this node as the root of the live region.
      node->AddBoolAttribute(ax::mojom::BoolAttribute::kContainerLiveAtomic,
                             true);
      node->AddStringAttribute(ax::mojom::StringAttribute::kContainerLiveStatus,
                               "polite");
      node->AddStringAttribute(
          ax::mojom::StringAttribute::kContainerLiveRelevant, "additions text");
      break;
    case AttributeUpdateType::kRemove:
      node->RemoveBoolAttribute(ax::mojom::BoolAttribute::kLiveAtomic);
      node->RemoveStringAttribute(ax::mojom::StringAttribute::kLiveStatus);
      node->RemoveStringAttribute(ax::mojom::StringAttribute::kLiveRelevant);
      node->RemoveBoolAttribute(ax::mojom::BoolAttribute::kContainerLiveAtomic);
      node->RemoveStringAttribute(
          ax::mojom::StringAttribute::kContainerLiveStatus);
      node->RemoveStringAttribute(
          ax::mojom::StringAttribute::kContainerLiveRelevant);
      break;
  }
}

std::unique_ptr<ui::AXNodeData> CreateStatusNodeStaticText(
    ui::AXNodeID id,
    ui::AXNodeData* parent_node) {
  // Creates a static text node for the status node to make it look like a
  // rendered text.
  std::unique_ptr<ui::AXNodeData> node = CreateNode(
      ax::mojom::Role::kStaticText, ax::mojom::Restriction::kReadOnly, id);
  node->relative_bounds = parent_node->relative_bounds;
  node->AddStringAttribute(ax::mojom::StringAttribute::kName, std::string());

  // The static text node will be added as the first node to its parent node as
  // the parent node will contain only this static text node.
  CHECK(parent_node->child_ids.empty());
  parent_node->child_ids.push_back(node->id);
  VLOG(2) << "Creating a static text for OCR status node.";
  return node;
}

std::unique_ptr<ui::AXNodeData> CreateStatusNode(ui::AXNodeID id,
                                                 ui::AXNodeData* parent_node,
                                                 bool currently_in_foreground) {
  // Create a status node that conveys a notification message and place the
  // message inside an appropriate ARIA landmark for easy navigation.
  std::unique_ptr<ui::AXNodeData> node = CreateNode(
      ax::mojom::Role::kStatus, ax::mojom::Restriction::kReadOnly, id);
  node->relative_bounds = parent_node->relative_bounds;
  if (currently_in_foreground) {
    UpdateStatusNodeLiveRegionAttributes(node.get(), AttributeUpdateType::kAdd);
  }

  // The status node will be added as the first node to its parent node as the
  // parent node will contain only this status node.
  CHECK(parent_node->child_ids.empty());
  parent_node->child_ids.push_back(node->id);
  VLOG(2) << "Creating an OCR status node.";
  return node;
}

// TODO(crbug.com/326131114): May need to give it a proper name or title.
// Revisit this banner node to understand why it is here besides navigation.
std::unique_ptr<ui::AXNodeData> CreateBannerNode(ui::AXNodeID id,
                                                 ui::AXNodeData* root_node) {
  // Create a banner node with an appropriate ARIA landmark for easy navigation.
  // This banner node will contain a status node later.
  std::unique_ptr<ui::AXNodeData> banner_node = CreateNode(
      ax::mojom::Role::kBanner, ax::mojom::Restriction::kReadOnly, id);
  // Set the origin of this node to be offscreen with an 1x1 rectangle as
  // both this wrapper and a status node don't have a visual element. The origin
  // of the doc is (0, 0), so setting (-1, -1) will make this node offscreen.
  banner_node->relative_bounds.bounds = gfx::RectF(-1, -1, 1, 1);
  banner_node->relative_bounds.offset_container_id = root_node->id;
  // As we create this status node's wrapper right after the PDF root node,
  // this node will be added as the first node to the PDF accessibility tree.
  CHECK(root_node->child_ids.empty());
  root_node->child_ids.push_back(banner_node->id);
  return banner_node;
}

// Replaces each contiguous run of Unicode digits in `text` with '#' (e.g.
// "Page 12 of 30" -> "Page # of #").
std::u16string NormalizeDigits(std::u16string_view text) {
  std::u16string result;
  result.reserve(text.size());
  bool prev_was_digit = false;
  for (size_t i = 0; i < text.size(); ++i) {
    base_icu::UChar32 code_point;
    if (!base::ReadUnicodeCharacter(text, &i, &code_point)) {
      continue;
    }
    if (u_isdigit(code_point)) {
      if (!prev_was_digit) {
        result.push_back(u'#');
        prev_was_digit = true;
      }
    } else {
      base::WriteUnicodeCharacter(code_point, &result);
      prev_was_digit = false;
    }
  }
  return result;
}

// Returns the whitespace-collapsed text of each page's direct children that
// have `role` and non-empty text, in page order.
std::vector<std::u16string> GetPageChildTextsWithRole(const ui::AXNode& root,
                                                      ax::mojom::Role role) {
  std::vector<std::u16string> texts;
  for (const ui::AXNode* page : root.children()) {
    if (page->GetRole() != ax::mojom::Role::kRegion) {
      continue;
    }
    for (const ui::AXNode* node : page->children()) {
      if (node->GetRole() != role) {
        continue;
      }
      std::u16string text =
          base::CollapseWhitespace(node->GetTextContentUTF16(),
                                   /*trim_sequences_with_line_breaks=*/false);
      if (!text.empty()) {
        texts.push_back(std::move(text));
      }
    }
  }
  return texts;
}

// Returns whether another text matches a text exactly (kRepeating), only after
// digits are normalized (kIncremental), or not at all (kUnique), given the
// number of occurrences of the text and of its digit-normalized form.
HeaderFooterRepetition GetRepetition(int exact_count, int normalized_count) {
  if (exact_count > 1) {
    return HeaderFooterRepetition::kRepeating;
  }
  if (normalized_count > 1) {
    return HeaderFooterRepetition::kIncremental;
  }
  return HeaderFooterRepetition::kUnique;
}

// Records to `histogram_name` how each of `texts` repeats within `texts`.
void RecordRepetition(std::string_view histogram_name,
                      const std::vector<std::u16string>& texts) {
  // std::map references stay valid across insertions, so each text can keep a
  // pointer to its final counts.
  std::map<std::u16string, int> exact_counts;
  std::map<std::u16string, int> normalized_counts;
  std::vector<const int*> exact_count_ptrs;
  std::vector<const int*> normalized_count_ptrs;
  exact_count_ptrs.reserve(texts.size());
  normalized_count_ptrs.reserve(texts.size());
  for (const std::u16string& text : texts) {
    int& exact_count = exact_counts[text];
    int& normalized_count = normalized_counts[NormalizeDigits(text)];
    ++exact_count;
    ++normalized_count;
    exact_count_ptrs.push_back(&exact_count);
    normalized_count_ptrs.push_back(&normalized_count);
  }

  for (size_t i = 0; i < texts.size(); ++i) {
    base::UmaHistogramEnumeration(
        histogram_name,
        GetRepetition(*exact_count_ptrs[i], *normalized_count_ptrs[i]));
  }
}

// Records how the text of each heuristically detected header and footer
// repeats across the pages of the PDF.
void RecordHeaderFooterRepetitionMetrics(const ui::AXNode* root) {
  if (!root) {
    return;
  }

  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  RecordRepetition(
      "Accessibility.PdfHeuristics.HeaderRepetition",
      GetPageChildTextsWithRole(*root, ax::mojom::Role::kSectionHeader));
  RecordRepetition(
      "Accessibility.PdfHeuristics.FooterRepetition",
      GetPageChildTextsWithRole(*root, ax::mojom::Role::kSectionFooter));
}

// Records whether each image in a multi-page untagged PDF has the same
// page-relative bounds as an image on another page.
void RecordImageBoundsRepetitionMetrics(
    const ui::AXTree& tree,
    const std::map<int32_t, PdfAccessibilityTree::ImageInfo>&
        node_id_to_image_info) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  std::vector<gfx::Rect> rects;
  std::map<gfx::Rect, base::flat_set<uint32_t>> page_indices_by_rect;
  for (const auto& [node_id, image_info] : node_id_to_image_info) {
    const ui::AXNode* image = tree.GetFromId(node_id);
    CHECK(image);
    // Image bounds are document-absolute, so subtract the page's origin.
    const ui::AXNode* page = image->GetParent();
    while (page->GetRole() != ax::mojom::Role::kRegion) {
      page = page->GetParent();
    }
    gfx::Rect rect = gfx::ToRoundedRect(
        image->data().relative_bounds.bounds -
        page->data().relative_bounds.bounds.OffsetFromOrigin());
    page_indices_by_rect[rect].insert(image_info.page_index);
    rects.push_back(rect);
  }

  for (const gfx::Rect& rect : rects) {
    base::UmaHistogramEnumeration(
        "Accessibility.PdfHeuristics.ImageBoundsRepetition",
        page_indices_by_rect[rect].size() > 1
            ? ImageBoundsRepetition::kRepeating
            : ImageBoundsRepetition::kUnique);
  }
}

}  // namespace

PdfAccessibilityTree::PdfAccessibilityTree(
    content::RenderFrame* render_frame,
    chrome_pdf::PdfAccessibilityActionHandler* action_handler,
    chrome_pdf::PdfAccessibilityImageFetcher* image_fetcher,
    blink::WebPluginContainer* plugin_container)
    : content::RenderFrameObserver(render_frame),
      blink::WebLocalFrameObserver(render_frame->GetWebFrame()),
      action_handler_(action_handler),
      image_fetcher_(image_fetcher),
      plugin_container_(plugin_container) {
  DCHECK(render_frame);
  DCHECK(action_handler_);
  CHECK(image_fetcher_);
  render_frame->GetAssociatedInterfaceRegistry()
      ->AddInterface<mojom::PdfAccessibility>(
          base::BindRepeating(&PdfAccessibilityTree::BindAccessibility,
                              weak_ptr_factory_.GetWeakPtr()));
  MaybeHandleAccessibilityChange(/*always_load_or_reload_accessibility=*/false);
}

PdfAccessibilityTree::~PdfAccessibilityTree() {
  if (render_frame()) {
    render_frame()->GetAssociatedInterfaceRegistry()->RemoveInterface(
        mojom::PdfAccessibility::Name_);
  }
  UpdateDependentObjects(/*set_this=*/false);
}

// static
bool PdfAccessibilityTree::IsDataFromPluginValid(
    const std::vector<chrome_pdf::AccessibilityTextRunInfo>& text_runs,
    const std::vector<chrome_pdf::AccessibilityCharInfo>& chars,
    const chrome_pdf::AccessibilityPageObjects& page_objects) {
  base::CheckedNumeric<uint32_t> char_length = 0;
  for (const chrome_pdf::AccessibilityTextRunInfo& text_run : text_runs)
    char_length += text_run.len;

  if (!char_length.IsValid() || char_length.ValueOrDie() != chars.size())
    return false;

  const std::vector<chrome_pdf::AccessibilityLinkInfo>& links =
      page_objects.links;
  if (!std::is_sorted(
          links.begin(), links.end(),
          CompareTextRunsWithRange<chrome_pdf::AccessibilityLinkInfo>)) {
    return false;
  }
  // Text run index of a `link` is out of bounds if it exceeds the size of
  // `text_runs`. The index denotes the position of the link relative to the
  // text runs. The index value equal to the size of `text_runs` indicates that
  // the link should be after the last text run.
  // `index_in_page` of every `link` should be with in the range of total number
  // of links, which is size of `links`.
  for (const chrome_pdf::AccessibilityLinkInfo& link : links) {
    base::CheckedNumeric<size_t> index = link.text_range.index;
    index += link.text_range.count;
    if (!index.IsValid() || index.ValueOrDie() > text_runs.size() ||
        link.index_in_page >= links.size()) {
      return false;
    }
  }

  const std::vector<chrome_pdf::AccessibilityImageInfo>& images =
      page_objects.images;
  if (!std::is_sorted(images.begin(), images.end(),
                      CompareTextRuns<chrome_pdf::AccessibilityImageInfo>)) {
    return false;
  }
  // Text run index of an `image` works on the same logic as the text run index
  // of a `link` as described above.
  for (const chrome_pdf::AccessibilityImageInfo& image : images) {
    if (image.text_run_index > text_runs.size())
      return false;
  }

  const std::vector<chrome_pdf::AccessibilityHighlightInfo>& highlights =
      page_objects.highlights;
  if (!std::is_sorted(
          highlights.begin(), highlights.end(),
          CompareTextRunsWithRange<chrome_pdf::AccessibilityHighlightInfo>)) {
    return false;
  }

  // Since highlights also span across text runs similar to links, the
  // validation method is the same.
  // `index_in_page` of a `highlight` follows the same index validation rules
  // as of links.
  for (const auto& highlight : highlights) {
    base::CheckedNumeric<size_t> index = highlight.text_range.index;
    index += highlight.text_range.count;
    if (!index.IsValid() || index.ValueOrDie() > text_runs.size() ||
        highlight.index_in_page >= highlights.size()) {
      return false;
    }
  }

  // Graphics span text runs like links and highlights, but each graphic must
  // contain at least one text run to be considered a form graphic.
  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    const std::vector<chrome_pdf::AccessibilityFormGraphicInfo>& graphics =
        page_objects.graphics;
    if (!std::ranges::is_sorted(
            graphics, CompareTextRunsWithRange<
                          chrome_pdf::AccessibilityFormGraphicInfo>)) {
      return false;
    }

    for (const auto& graphic : graphics) {
      base::CheckedNumeric<size_t> index = graphic.text_range.index;
      index += graphic.text_range.count;
      if (graphic.text_range.count == 0 || !index.IsValid() ||
          index.ValueOrDie() > text_runs.size()) {
        return false;
      }
    }

    for (const chrome_pdf::AccessibilityLineSegment& segment :
         page_objects.line_segments) {
      if (!std::isfinite(segment.start.x()) ||
          !std::isfinite(segment.start.y()) ||
          !std::isfinite(segment.end.x()) || !std::isfinite(segment.end.y()) ||
          segment.start == segment.end) {
        return false;
      }
    }

    for (const gfx::RectF& rect : page_objects.filled_rects) {
      if (!std::isfinite(rect.x()) || !std::isfinite(rect.y()) ||
          !std::isfinite(rect.width()) || !std::isfinite(rect.height()) ||
          rect.IsEmpty()) {
        return false;
      }
    }
  }

  return true;
}

void PdfAccessibilityTree::SetAccessibilityViewportInfo(
    chrome_pdf::AccessibilityViewportInfo viewport_info) {
  // This call may trigger layout, and ultimately self-deletion; see
  // crbug.com/1274376 for details.
  PostAfterAXLayoutClean(base::BindOnce(
      &PdfAccessibilityTree::DoSetAccessibilityViewportInfo,
      async_updates_weak_ptr_factory_.GetWeakPtr(), std::move(viewport_info)));
}

void PdfAccessibilityTree::DoSetAccessibilityViewportInfo(
    const chrome_pdf::AccessibilityViewportInfo& viewport_info) {
  zoom_ = viewport_info.zoom;
  scale_ = viewport_info.scale;
  CHECK_GT(zoom_, 0);
  CHECK_GT(scale_, 0);
  scroll_ = gfx::PointF(viewport_info.scroll).OffsetFromOrigin();
  offset_ = gfx::PointF(viewport_info.offset).OffsetFromOrigin();
  selection_ = viewport_info.selection;

  if (tree_.size() > 1) {
    ui::AXNode* root = tree_.root();
    ui::AXNodeData root_data = root->data();
    root_data.relative_bounds.transform = MakeTransformFromViewInfo();
    root->SetData(root_data);
    UpdateAXTreeDataFromSelection();
    MarkPluginContainerDirty();
  }
}

void PdfAccessibilityTree::SetAccessibilityDocInfo(
    std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info) {
  CHECK(doc_info);
  const uint64_t generation = ++issued_doc_info_generation_;
  // This call may trigger layout, and ultimately self-deletion; see
  // crbug.com/1274376 for details.
  PostAfterAXLayoutClean(
      base::BindOnce(&PdfAccessibilityTree::DoSetAccessibilityDocInfo,
                     async_updates_weak_ptr_factory_.GetWeakPtr(),
                     std::move(doc_info), generation));
}

void PdfAccessibilityTree::DoSetAccessibilityDocInfo(
    std::unique_ptr<chrome_pdf::AccessibilityDocInfo> doc_info,
    uint64_t doc_info_generation) {
  CHECK(doc_info);
  if (doc_info_generation != issued_doc_info_generation_) {
    return;
  }
  auto obj = GetPluginContainerAXObject();
  if (!obj) {
    if (features::IsAccessibilityAsyncActionsEnabled()) {
      SchedulePendingAccessibilityLoad(/*reload=*/true);
    }
    return;
  }
  if (UpdateDependentObjects(/*set_this=*/true)) {
    // Reattaching the plugin tree source and rebuilding from this latest
    // DocInfo satisfies any pending reload queued by AccessibilityModeChanged()
    // or a previously hidden container, so cancel the redundant reload.
    ClearPendingAccessibilityReload();
  }

  ClearAccessibilityNodes();
  applied_doc_info_generation_ = doc_info_generation;
  page_count_ = doc_info->page_count;
  is_tagged_ = doc_info->is_tagged;
  doc_structure_tree_root_ = std::move(doc_info->structure_tree_root);

  doc_node_ =
      CreateNode(ax::mojom::Role::kPdfRoot, ax::mojom::Restriction::kReadOnly,
                 obj->GenerateAXID());
  doc_node_->AddState(ax::mojom::State::kFocusable);
  doc_node_->AddStringAttribute(ax::mojom::StringAttribute::kName,
                                l10n_util::GetPluralStringFUTF8(
                                    IDS_PDF_DOCUMENT_PAGE_COUNT, page_count_));
  // Prefer the validated language tag from the document metadata, which is
  // available for both tagged and untagged PDFs. Fall back to the structure
  // tree root's /Lang entry, which only exists for tagged PDFs.
  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled() &&
      !doc_info->language.empty()) {
    doc_node_->AddStringAttribute(ax::mojom::StringAttribute::kLanguage,
                                  doc_info->language);
  } else if (doc_structure_tree_root_ &&
             !doc_structure_tree_root_->language.empty()) {
    doc_node_->AddStringAttribute(ax::mojom::StringAttribute::kLanguage,
                                  doc_structure_tree_root_->language);
  }

  // Because all of the coordinates are expressed relative to the
  // doc's coordinates, the origin of the doc must be (0, 0). Its
  // width and height will be updated as we add each page so that the
  // doc's bounding box surrounds all pages.
  doc_node_->relative_bounds.bounds = gfx::RectF(0, 0, 1, 1);

  // This notification node needs to be added as the first node in the PDF
  // accessibility tree so that the user will reach out to this node first when
  // navigating the PDF accessibility tree.
  banner_node_ = CreateBannerNode(obj->GenerateAXID(), doc_node_.get());
  status_node_ = CreateStatusNode(obj->GenerateAXID(), banner_node_.get(),
                                  currently_in_foreground_);
  status_node_text_ =
      CreateStatusNodeStaticText(obj->GenerateAXID(), status_node_.get());

  SetStatusMessage(IDS_PDF_LOADING_TO_A11Y_TREE);

  // Create a PDF accessibility tree with the status node first to notify users
  // that PDF content is being loaded.
  ui::AXTreeUpdate update;
  // We need to set the `AXTreeID` both in the `AXTreeUpdate` and the
  // `AXTreeData` member because the constructor of `AXTree` might expect the
  // tree to be constructed with a valid tree ID.
  update.has_tree_data = true;
  const auto& tree_id = render_frame()->GetWebFrame()->GetAXTreeID();
  update.tree_data.tree_id = tree_id;
  tree_data_.tree_id = tree_id;
  tree_data_.focus_id = doc_node_->id;
  update.root_id = doc_node_->id;
  update.nodes = {*doc_node_, *banner_node_, *status_node_, *status_node_text_};
  if (!tree_.Unserialize(update)) {
    LOG(FATAL) << tree_.error();
  }

  MarkPluginContainerDirty();
}

void PdfAccessibilityTree::SetAccessibilityPageInfo(
    chrome_pdf::AccessibilityPageInfo page_info,
    std::vector<chrome_pdf::AccessibilityTextRunInfo> text_runs,
    std::vector<chrome_pdf::AccessibilityCharInfo> chars,
    chrome_pdf::AccessibilityPageObjects page_objects) {
  const uint64_t generation = issued_doc_info_generation_;
  // This call may trigger layout, and ultimately self-deletion; see
  // crbug.com/1274376 for details.
  PostAfterAXLayoutClean(
      base::BindOnce(&PdfAccessibilityTree::DoSetAccessibilityPageInfo,
                     async_updates_weak_ptr_factory_.GetWeakPtr(),
                     std::move(page_info), std::move(text_runs),
                     std::move(chars), std::move(page_objects), generation));
}

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
void PdfAccessibilityTree::OnHasSearchifyText() {
  if (!render_frame()) {
    return;
  }
  content::RenderAccessibility* render_accessibility =
      render_frame()->GetRenderAccessibility();
  bool screen_reader_mode =
      (render_accessibility && render_accessibility->GetAXMode().has_mode(
                                   ui::AXMode::kExtendedProperties));
  base::UmaHistogramBoolean(
      "Accessibility.ScreenAI.Searchify.ScreenReaderModeEnabled",
      screen_reader_mode);
}
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)

void PdfAccessibilityTree::GetImageForNode(int32_t ax_node_id,
                                           GetImageForNodeCallback callback) {
  std::optional<ImageInfo> info = GetImageInfo(ax_node_id);
  if (!info) {
    std::move(callback).Run(SkBitmap());
    return;
  }
  std::move(callback).Run(image_fetcher_->GetImageBitmap(
      info->page_index, info->page_object_index, kMaxImageDimension));
}

void PdfAccessibilityTree::SetBlockHighlight(int32_t anchor_node_id,
                                             uint32_t anchor_offset,
                                             int32_t focus_node_id,
                                             uint32_t focus_offset) {
  // Node IDs or offsets can be stale if the tree was rebuilt (e.g. on
  // Searchify/OCR or accessibility reload) while the IPC was in flight.
  std::optional<chrome_pdf::PageCharacterIndex> start =
      GetPageCharacterIndex(anchor_node_id, anchor_offset);
  std::optional<chrome_pdf::PageCharacterIndex> end =
      start ? GetPageCharacterIndex(focus_node_id, focus_offset) : std::nullopt;
  const bool success = start.has_value() && end.has_value();
  base::UmaHistogramBoolean("Accessibility.PDF.SetBlockHighlight.Success",
                            success);
  if (!success) {
    return;
  }
  action_handler_->SetBlockHighlight(*start, *end);
}

void PdfAccessibilityTree::ClearBlockHighlight() {
  action_handler_->ClearBlockHighlight();
}

void PdfAccessibilityTree::DoSetAccessibilityPageInfo(
    const chrome_pdf::AccessibilityPageInfo& page_info,
    const std::vector<chrome_pdf::AccessibilityTextRunInfo>& text_runs,
    const std::vector<chrome_pdf::AccessibilityCharInfo>& chars,
    const chrome_pdf::AccessibilityPageObjects& page_objects,
    uint64_t doc_info_generation) {
  // Ignore page info if DocInfo has not created the root yet or if a newer
  // DocInfo was issued but has not been applied (e.g. dropped while hidden or
  // while accessibility was off).
  if (!doc_node_ || doc_info_generation != applied_doc_info_generation_ ||
      applied_doc_info_generation_ != issued_doc_info_generation_) {
    return;
  }

  // Outdated calls are ignored.
  uint32_t page_index = page_info.page_index;
  if (page_index != next_page_index_)
    return;

  auto obj = GetPluginContainerAXObject();
  if (!obj) {
    if (features::IsAccessibilityAsyncActionsEnabled()) {
      SchedulePendingAccessibilityLoad(/*reload=*/true);
    }
    return;
  }

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  bool first_searchified_page = page_info.is_searchified && !did_searchify_run_;
  did_searchify_run_ |= page_info.is_searchified;
  if (!was_text_converted_from_image_ && page_info.is_searchified) {
    // `page_info.is_searchified` is true when Searchify is run on the page, but
    // if it did not find any text, `is_searchified` will be false for all
    // `text_run`s.
    for (const auto& text_run : text_runs) {
      if (text_run.is_searchified) {
        was_text_converted_from_image_ = true;
        break;
      }
    }
  }
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)

  // If unsanitized data is found, don't trust it and stop creation of the
  // accessibility tree. Now that we already created the initial tree with the
  // root node and the status node, destroy the existing tree as well.
  if (!invalid_plugin_message_received_) {
    invalid_plugin_message_received_ =
        !IsDataFromPluginValid(text_runs, chars, page_objects);
  }
  if (invalid_plugin_message_received_) {
    status_reset_weak_ptr_factory_.InvalidateWeakPtrs();
    if (tree_.root()) {
      tree_.Destroy();
      banner_node_.reset();
      status_node_.reset();
      status_node_text_.reset();
      node_id_to_image_info_.clear();
    }
    return;
  }

  CHECK_LT(page_index, page_count_);
  ++next_page_index_;
  // Update `had_accessible_text_` before calling `AddPageContent()` as this
  // variable will be used inside of `AddPageContent()`. If the page is
  // searchified, it indicates that the page was not originally accessible.
#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  had_accessible_text_ |= (!page_info.is_searchified && !text_runs.empty());
#else
  had_accessible_text_ |= !text_runs.empty();
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)

  AddPageContent(page_info, page_index, text_runs, chars, page_objects);

  bool has_image = !page_objects.images.empty();
  did_have_an_image_ |= has_image;
#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  // Mirrors the heuristic in `PDFiumEngine::ScheduleSearchifyIfNeeded()`,
  // which only searchifies pages that have images and no text.
  had_image_only_page_ |= has_image && text_runs.empty();
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)

  if (page_index == page_count_ - 1) {
    SetFinalStatusMessage();
    if (!had_accessible_text_) {
      base::UmaHistogramCounts1000(
          "Accessibility.PdfOcr.InaccessiblePdfPageCount", page_count_);
    }
  } else {
#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
    // If this is the first page with searchify results, notify the user that
    // OCR is in progress.
    if (first_searchified_page) {
      SetStatusMessage(IDS_PDF_OCR_IN_PROGRESS);
    }
#endif
  }

  UnserializeNodes();

  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled() &&
      !is_tagged_ && page_index == page_count_ - 1) {
    base::UmaHistogramCounts1000(
        "Accessibility.PdfHeuristics.ImageCountPerDocument",
        node_id_to_image_info_.size());
    if (page_count_ > 1) {
      RecordHeaderFooterRepetitionMetrics(tree_.root());
      RecordImageBoundsRepetitionMetrics(tree_, node_id_to_image_info_);
    }
  }
}

void PdfAccessibilityTree::SetFinalStatusMessage() {
#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  if (did_searchify_run_) {
    SetStatusMessage(was_text_converted_from_image_ ? IDS_PDF_OCR_COMPLETED
                                                    : IDS_PDF_OCR_NO_RESULT);
    return;
  }
  // Show promotion if the PDF had a page that would have been searchified
  // (images but no text), but searchify did not run. Pages with text are never
  // searchified, so images on them do not indicate that searchify failed.
  // Promotion is not needed when searchify ran but did not find any results.
  if (had_image_only_page_) {
    SetStatusMessage(IDS_PDF_OCR_FEATURE_ALERT);
    return;
  }
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  if (had_accessible_text_ || !did_have_an_image_) {
    // Set the status node to notify users that the PDF content has been loaded
    // into an accessibility tree.
    SetStatusMessage(IDS_PDF_LOADED_TO_A11Y_TREE);

    // Reset the status node's attributes after a delay. This delay allows
    // screen reader to deliver the user the notification message set above.
    status_reset_weak_ptr_factory_.InvalidateWeakPtrs();
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(
            &PdfAccessibilityTree::PostAfterAXLayoutClean,
            status_reset_weak_ptr_factory_.GetWeakPtr(),
            base::BindOnce(&PdfAccessibilityTree::ResetStatusNodeAttributes,
                           status_reset_weak_ptr_factory_.GetWeakPtr())),
        kDelayBeforeResettingStatusNode);
  }
}

void PdfAccessibilityTree::AddPageContent(
    const chrome_pdf::AccessibilityPageInfo& page_info,
    uint32_t page_index,
    const std::vector<chrome_pdf::AccessibilityTextRunInfo>& text_runs,
    const std::vector<chrome_pdf::AccessibilityCharInfo>& chars,
    const chrome_pdf::AccessibilityPageObjects& page_objects) {
  CHECK(doc_node_);
  auto obj = GetPluginContainerAXObject();
  CHECK(obj);

  const chrome_pdf::AccessibilityStructureElement* page_structure_tree =
      nullptr;
  if (doc_structure_tree_root_) {
    CHECK_EQ(doc_structure_tree_root_->children.size(), page_count_);
    page_structure_tree = doc_structure_tree_root_->children[page_index].get();
  }

  PdfAccessibilityTreeBuilder tree_builder(
      /*mark_headings_using_heuristic=*/!is_tagged_, text_runs, chars,
      page_objects, page_info, page_index, page_structure_tree, doc_node_.get(),
      &(*obj), &nodes_, &node_id_to_page_char_index_,
      &node_id_to_annotation_info_, &node_id_to_image_info_);
  tree_builder.BuildPageTree();
}

void PdfAccessibilityTree::UnserializeNodes() {
  auto obj = GetPluginContainerAXObject();
  CHECK(obj);

  doc_node_->relative_bounds.transform = MakeTransformFromViewInfo();

  ui::AXTreeUpdate update;
  update.root_id = doc_node_->id;
  update.nodes.reserve(nodes_.size() + 3);
  update.nodes.push_back(*doc_node_);
  update.nodes.push_back(*status_node_);
  update.nodes.push_back(*status_node_text_);
  for (const auto& node : nodes_) {
    obj->MarkPluginDescendantDirty(node->id);
    update.nodes.push_back(std::move(*node));
  }

  if (!tree_.Unserialize(update))
    LOG(FATAL) << tree_.error();

  UpdateAXTreeDataFromSelection();

  MarkPluginContainerDirty();

  nodes_.clear();
}

void PdfAccessibilityTree::SetStatusMessage(int message_id) {
  CHECK(status_node_);
  CHECK(status_node_text_);
  const std::string message = l10n_util::GetStringUTF8(message_id);
  VLOG(2) << "Setting the status node with message: " << message;
  status_node_->SetNameChecked(message);
  status_node_text_->SetNameChecked(message);

  auto obj = GetPluginContainerAXObject();
  CHECK(obj);
  obj->MarkPluginDescendantDirty(banner_node_->id);
}

void PdfAccessibilityTree::ResetStatusNodeAttributes() {
  CHECK(doc_node_);
  CHECK(status_node_);
  CHECK(status_node_text_);
  // Clear out its live region and name attributes as it is no longer necessary
  // to keep the status node in this case. The node may not have live region
  // attributes. However, it is okay to try removing them from the node as
  // removing will be performed only when the node has those attributes.
  UpdateStatusNodeLiveRegionAttributes(status_node_.get(),
                                       AttributeUpdateType::kRemove);
  status_node_->RemoveStringAttribute(ax::mojom::StringAttribute::kName);
  status_node_text_->RemoveStringAttribute(ax::mojom::StringAttribute::kName);

  ui::AXTreeUpdate update;
  update.root_id = doc_node_->id;
  // `status_node_` has been either cleared out or set with a new message, so
  // add it to `ui::AXTreeUpdate`.
  update.nodes = {*status_node_, *status_node_text_};
  if (!tree_.Unserialize(update)) {
    LOG(FATAL) << tree_.error();
  }
  MarkPluginContainerDirty();
}

void PdfAccessibilityTree::UpdateAXTreeDataFromSelection() {
  // The tree should contain a node for each page and one additional node, a
  // status node (see UnserializeNodes()). If the tree is not yet fully
  // populated with these nodes, a selection should not be possible.
  if (page_count_ != tree_.root()->children().size() - 1) {
    return;
  }

  tree_data_.sel_is_backward = false;
  if (selection_.start.page_index > selection_.end.page_index) {
    tree_data_.sel_is_backward = true;
  } else if (selection_.start.page_index == selection_.end.page_index &&
             selection_.start.char_index > selection_.end.char_index) {
    tree_data_.sel_is_backward = true;
  }

  FindNodeOffset(tree_data_.sel_is_backward, selection_.start.page_index,
                 selection_.start.char_index, &tree_data_.sel_anchor_object_id,
                 &tree_data_.sel_anchor_offset);

  FindNodeOffset(!tree_data_.sel_is_backward, selection_.end.page_index,
                 selection_.end.char_index, &tree_data_.sel_focus_object_id,
                 &tree_data_.sel_focus_offset);
}

void PdfAccessibilityTree::FindNodeOffsetForTesting(
    bool end_of_selection,
    uint32_t page_index,
    uint32_t page_char_index,
    int32_t* out_node_id,
    int32_t* out_node_char_index) const {
  FindNodeOffset(end_of_selection, page_index, page_char_index, out_node_id,
                 out_node_char_index);
}

void PdfAccessibilityTree::FindNodeOffset(bool end_of_selection,
                                          uint32_t page_index,
                                          uint32_t page_char_index,
                                          int32_t* out_node_id,
                                          int32_t* out_node_char_index) const {
  *out_node_id = -1;
  *out_node_char_index = 0;
  ui::AXNode* root = tree_.root();
  // Use page_index + 1 since the first node in the tree is the status node, not
  // an actual page node.
  if (page_index + 1 >= root->children().size()) {
    return;
  }
  ui::AXNode* page = root->children()[page_index + 1];

  for (ui::AXNode* child : page->children()) {
    if (RecursiveFindNodeOffset(end_of_selection, child, page_char_index,
                                out_node_id, out_node_char_index)) {
      return;
    }
  }
}

bool PdfAccessibilityTree::RecursiveFindNodeOffset(
    bool end_of_selection,
    ui::AXNode* node,
    uint32_t page_char_index,
    int32_t* out_node_id,
    int32_t* out_node_char_index) const {
  if (node->GetRole() != ax::mojom::Role::kStaticText) {
    // For non-static-text container nodes (such as paragraphs or headings),
    // recursively search through child nodes to locate the target static text
    // node.
    for (ui::AXNode* child : node->GetAllChildren()) {
      if (RecursiveFindNodeOffset(end_of_selection, child, page_char_index,
                                  out_node_id, out_node_char_index)) {
        return true;
      }
    }
    return false;
  }

  // Static text nodes concatenate text across multiple line text runs. When
  // non-space whitespace (such as '\r\n') is collapsed into a single space
  // or non-whitespace control characters are filtered out, the character
  // length of the static text node string diverges from PDFium's raw
  // character array length.
  //
  // If the static text node has no inline text box children, fall back to
  // using the static text node's own registered PDFium start index.
  if (node->GetAllChildren().empty()) {
    auto iter = node_id_to_page_char_index_.find(node->id());
    if (iter == node_id_to_page_char_index_.end()) {
      return false;
    }
    uint32_t len = node->GetTextContentLengthUTF16();
    if (std::optional<uint32_t> offset = GetCharOffsetInRun(
            end_of_selection, page_char_index, iter->second.char_index, len)) {
      *out_node_id = node->id();
      *out_node_char_index = *offset;
      return true;
    }
    return false;
  }

  // When inline text box children exist, iterate through each child line run
  // to match `page_char_index` against that specific line run's PDFium start
  // index in `node_id_to_page_char_index_`. This prevents character offset
  // drift across lines.
  uint32_t accumulated_static_offset = 0;
  for (ui::AXNode* child : node->GetAllChildren()) {
    auto iter = node_id_to_page_char_index_.find(child->id());
    // All inline text box children created in `PdfAccessibilityTreeBuilder`
    // are guaranteed to be registered in `node_id_to_page_char_index_`.
    CHECK(iter != node_id_to_page_char_index_.end());
    uint32_t child_len = child->GetTextContentLengthUTF16();
    if (std::optional<uint32_t> offset =
            GetCharOffsetInRun(end_of_selection, page_char_index,
                               iter->second.char_index, child_len)) {
      *out_node_id = node->id();
      *out_node_char_index = accumulated_static_offset + *offset;
      return true;
    }
    // Accumulate the length of this child node to compute parent offsets.
    accumulated_static_offset += child_len;
  }
  return false;
}

std::optional<chrome_pdf::PageCharacterIndex>
PdfAccessibilityTree::FindCharacterOffset(const ui::AXNode& node,
                                          uint32_t char_offset_in_node) const {
  // If the target node is a static text node with inline text box children,
  // break down `char_offset_in_node` across its child inline text box nodes.
  // Each child inline text box has a distinct PDFium start index in
  // `node_id_to_page_char_index_`, which avoids character offset drift when
  // converting accessibility tree offsets back to PDFium character indices.
  if (node.GetRole() == ax::mojom::Role::kStaticText &&
      !node.GetAllChildren().empty()) {
    uint32_t remaining_offset = char_offset_in_node;
    const std::vector<raw_ptr<ui::AXNode, DanglingUntriaged>>& children =
        node.GetAllChildren();
    for (size_t i = 0; i < children.size(); ++i) {
      ui::AXNode* child = children[i];
      uint32_t child_len = child->GetTextContentLengthUTF16();
      bool is_last_child = (i == children.size() - 1);
      // Identify which child inline text box contains `remaining_offset`.
      if (remaining_offset < child_len || is_last_child) {
        auto iter = node_id_to_page_char_index_.find(child->id());
        // All inline text box children created in
        // `PdfAccessibilityTreeBuilder` are guaranteed to be registered in
        // `node_id_to_page_char_index_`.
        CHECK(iter != node_id_to_page_char_index_.end());
        uint32_t offset_in_child = std::min(remaining_offset, child_len);
        return chrome_pdf::PageCharacterIndex{
            iter->second.page_index,
            iter->second.char_index + offset_in_child};
      }
      remaining_offset -= child_len;
    }
  }

  // Fallback for nodes directly registered in `node_id_to_page_char_index_`
  // (e.g. inline text box nodes or static text nodes without children).
  auto iter = node_id_to_page_char_index_.find(GetId(&node));
  if (iter == node_id_to_page_char_index_.end()) {
    return std::nullopt;
  }
  return chrome_pdf::PageCharacterIndex{
      iter->second.page_index, iter->second.char_index + char_offset_in_node};
}

void PdfAccessibilityTree::ClearAccessibilityNodes() {
  status_reset_weak_ptr_factory_.InvalidateWeakPtrs();
  next_page_index_ = 0;
  doc_node_.reset();
  status_node_.reset();
  banner_node_.reset();
  nodes_.clear();
  node_id_to_page_char_index_.clear();
  node_id_to_annotation_info_.clear();
  node_id_to_image_info_.clear();
  had_accessible_text_ = false;
  did_have_an_image_ = false;
#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  was_text_converted_from_image_ = false;
  did_searchify_run_ = false;
  had_image_only_page_ = false;
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
}

std::optional<blink::WebAXObject>
PdfAccessibilityTree::GetPluginContainerAXObject() {
  // Might be nullptr within tests.
  if (!plugin_container_) {
    CHECK_IS_TEST();
    if (force_plugin_ax_object_for_testing_.IsDetached()) {
      return std::nullopt;
    }
    return blink::WebAXObject(force_plugin_ax_object_for_testing_);
  }

  blink::WebElement element = plugin_container_->GetElement();
  if (element.IsNull()) {
    return std::nullopt;
  }

  const bool update_layout = !features::IsAccessibilityAsyncActionsEnabled();
  if (!update_layout) {
    blink::WebDocument document = element.GetDocument();
    if (!blink::WebAXObject::IsLayoutClean(document) ||
        blink::WebAXObject::IsDirty(document)) {
      return std::nullopt;
    }
  }

  blink::WebAXObject obj =
      blink::WebAXObject::FromWebNode(element, update_layout);
  if (obj.IsDetached() || (!update_layout && !obj.IsIncludedInTree())) {
    return std::nullopt;
  }
  return obj;
}

std::unique_ptr<gfx::Transform>
PdfAccessibilityTree::MakeTransformFromViewInfo() const {
  double applicable_scale_factor = scale_;
  auto transform = std::make_unique<gfx::Transform>();
  // `scroll_` represents the offset from which PDF content starts. It is the
  // height of the PDF toolbar and the width of sidenav in pixels if it is open.
  // Sizes of PDF toolbar and sidenav do not change with zoom.
  transform->Scale(applicable_scale_factor, applicable_scale_factor);
  transform->Translate(-scroll_);
  transform->Scale(zoom_, zoom_);
  transform->Translate(offset_);
  return transform;
}

PdfAccessibilityTree::AnnotationInfo::AnnotationInfo(uint32_t page_index,
                                                     uint32_t annotation_index)
    : page_index(page_index), annotation_index(annotation_index) {}

PdfAccessibilityTree::AnnotationInfo::AnnotationInfo(
    const AnnotationInfo& other) = default;

PdfAccessibilityTree::AnnotationInfo::~AnnotationInfo() = default;

//
// AXTreeSource implementation.
//

bool PdfAccessibilityTree::GetTreeData(ui::AXTreeData* tree_data) const {
  // This tree may not yet be fully constructed.
  if (!tree_.root()) {
    return false;
  }

  tree_data->tree_id = render_frame()->GetWebFrame()->GetAXTreeID();
  // The PDF's content is loaded once all of its pages are in the tree. This is
  // always set, since otherwise the embedding document's tree data, which is
  // loaded before the PDF, could be used.
  tree_data->loaded = next_page_index_ == page_count_;
  tree_data->focus_id = tree_data_.focus_id;
  tree_data->sel_is_backward = tree_data_.sel_is_backward;
  tree_data->sel_anchor_object_id = tree_data_.sel_anchor_object_id;
  tree_data->sel_anchor_offset = tree_data_.sel_anchor_offset;
  tree_data->sel_focus_object_id = tree_data_.sel_focus_object_id;
  tree_data->sel_focus_offset = tree_data_.sel_focus_offset;
  return true;
}

ui::AXNode* PdfAccessibilityTree::GetRoot() const {
  return tree_.root();
}

ui::AXNode* PdfAccessibilityTree::GetFromId(int32_t id) const {
  return tree_.GetFromId(id);
}

int32_t PdfAccessibilityTree::GetId(const ui::AXNode* node) const {
  return node->id();
}

size_t PdfAccessibilityTree::GetChildCount(const ui::AXNode* node) const {
  return node->children().size();
}

const ui::AXNode* PdfAccessibilityTree::ChildAt(const ui::AXNode* node,
                                                size_t index) const {
  return node->children()[index];
}

ui::AXNode* PdfAccessibilityTree::GetParent(const ui::AXNode* node) const {
  return node->parent();
}

bool PdfAccessibilityTree::IsIgnored(const ui::AXNode* node) const {
  return node->IsIgnored();
}

bool PdfAccessibilityTree::IsEqual(const ui::AXNode* node1,
                                   const ui::AXNode* node2) const {
  return node1 == node2;
}

const ui::AXNode* PdfAccessibilityTree::GetNull() const {
  return nullptr;
}

void PdfAccessibilityTree::SerializeNode(const ui::AXNode* node,
                                         ui::AXNodeData* out_data) const {
  *out_data = node->data();
}

std::unique_ptr<ui::AXActionTarget> PdfAccessibilityTree::CreateActionTarget(
    ui::AXNodeID id) {
  ui::AXNode* target_node = GetFromId(id);
  if (!target_node) {
    return std::make_unique<ui::NullAXActionTarget>();
  }
  return std::make_unique<PdfAXActionTarget>(*target_node, this);
}

void PdfAccessibilityTree::AccessibilityModeChanged(const ui::AXMode& mode) {
  CHECK(render_frame());
  if (mode.is_mode_off() || !render_frame()->GetRenderAccessibility()) {
    CancelPendingAsyncUpdates();
    UpdateDependentObjects(/*set_this=*/false);
    return;
  }

  MaybeHandleAccessibilityChange(
      /*always_load_or_reload_accessibility=*/true);
}

void PdfAccessibilityTree::OnDestruct() {
  CancelPendingAsyncUpdates();
}

void PdfAccessibilityTree::WasHidden() {
  currently_in_foreground_ = false;
}

void PdfAccessibilityTree::WasShown() {
  currently_in_foreground_ = true;
}

bool PdfAccessibilityTree::ShowContextMenu() {
  auto obj = GetPluginContainerAXObject();
  if (!obj) {
    return false;
  }

  ui::AXActionData action_data;
  action_data.action = ax::mojom::Action::kShowContextMenu;
  return obj->PerformAction(action_data);
}

bool PdfAccessibilityTree::SetChildTree(const ui::AXNodeID& target_node_id,
                                        const ui::AXTreeID& child_tree_id) {
  ui::AXNode* target_node = tree_.GetFromId(target_node_id);
  if (!target_node) {
    return false;
  }
  // `nodes_` will be empty once they are unserialized to `tree_`.
  if (!nodes_.empty()) {
    // The `tree_` is not yet fully loaded, thus unable to stitch.
    return false;
  }
  auto obj = GetPluginContainerAXObject();
  if (!obj) {
    return false;
  }
  ui::AXTreeUpdate tree_update;
  ui::AXNodeData target_node_data = target_node->data();
  target_node_data.child_ids = {};
  target_node_data.AddChildTreeId(child_tree_id);
  tree_update.root_id = doc_node_->id;
  tree_update.nodes = {target_node_data};
  CHECK(tree_.Unserialize(tree_update)) << tree_.error();
  MarkPluginContainerDirty();
  return true;
}

void PdfAccessibilityTree::HandleAction(
    const chrome_pdf::AccessibilityActionData& action_data) {
  action_handler_->HandleAccessibilityAction(action_data);
}

std::optional<PdfAccessibilityTree::AnnotationInfo>
PdfAccessibilityTree::GetPdfAnnotationInfoFromAXNode(int32_t ax_node_id) const {
  auto iter = node_id_to_annotation_info_.find(ax_node_id);
  if (iter == node_id_to_annotation_info_.end())
    return std::nullopt;

  return AnnotationInfo(iter->second.page_index, iter->second.annotation_index);
}

std::optional<PdfAccessibilityTree::ImageInfo>
PdfAccessibilityTree::GetImageInfo(int32_t ax_node_id) const {
  auto it = node_id_to_image_info_.find(ax_node_id);
  if (it == node_id_to_image_info_.end()) {
    return std::nullopt;
  }
  return it->second;
}

void PdfAccessibilityTree::PostAfterAXLayoutClean(base::OnceClosure callback) {
  if (!features::IsAccessibilityAsyncActionsEnabled()) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(callback));
    return;
  }
  if (!render_frame() || !render_frame()->GetRenderAccessibility()) {
    return;
  }
  blink::WebDocument document =
      plugin_container_ ? plugin_container_->GetDocument()
                        : render_frame()->GetWebFrame()->GetDocument();
  CHECK(!document.IsNull());
  blink::WebAXObject::RunAfterLayoutClean(document, std::move(callback),
                                          /*allow_unthrottle=*/false);
}

void PdfAccessibilityTree::ClearPendingAccessibilityReload() {
  pending_accessibility_reload_.reset();
  retry_weak_ptr_factory_.InvalidateWeakPtrs();
  serialization_observer_subscription_ = {};
}

void PdfAccessibilityTree::CancelPendingAsyncUpdates() {
  status_reset_weak_ptr_factory_.InvalidateWeakPtrs();
  async_updates_weak_ptr_factory_.InvalidateWeakPtrs();
  ClearPendingAccessibilityReload();
}

void PdfAccessibilityTree::SchedulePendingAccessibilityLoad(bool reload) {
  content::RenderAccessibility* render_accessibility =
      render_frame() ? render_frame()->GetRenderAccessibility() : nullptr;
  if (!plugin_container_ || !render_accessibility) {
    return;
  }
  const bool was_pending = pending_accessibility_reload_.has_value();
  pending_accessibility_reload_ =
      pending_accessibility_reload_.value_or(false) || reload;
  if (!was_pending) {
    serialization_observer_subscription_ =
        render_accessibility->AddSerializationObserver(base::BindRepeating(
            &PdfAccessibilityTree::OnAccessibilityTreeSerialized,
            async_updates_weak_ptr_factory_.GetWeakPtr()));
    PostAfterAXLayoutClean(
        base::BindOnce(&PdfAccessibilityTree::RetryPendingAccessibilityLoad,
                       retry_weak_ptr_factory_.GetWeakPtr()));
  }
}

void PdfAccessibilityTree::OnAccessibilityTreeSerialized() {
  if (!pending_accessibility_reload_.has_value() ||
      retry_weak_ptr_factory_.HasWeakPtrs()) {
    return;
  }
  PostAfterAXLayoutClean(
      base::BindOnce(&PdfAccessibilityTree::RetryPendingAccessibilityLoad,
                     retry_weak_ptr_factory_.GetWeakPtr()));
}

void PdfAccessibilityTree::RetryPendingAccessibilityLoad() {
  retry_weak_ptr_factory_.InvalidateWeakPtrs();
  if (!pending_accessibility_reload_.has_value()) {
    return;
  }
  if (!UpdateDependentObjects(/*set_this=*/true)) {
    // Stay passively subscribed to serialization updates without re-enqueueing
    // onto RunAfterLayoutClean() on an already-clean document.
    return;
  }
  const bool reload = *pending_accessibility_reload_;
  ClearPendingAccessibilityReload();
  reload ? action_handler_->LoadOrReloadAccessibility()
         : action_handler_->EnableAccessibility();
}

void PdfAccessibilityTree::MaybeHandleAccessibilityChange(
    bool always_load_or_reload_accessibility) {
  if (!render_frame() || !render_frame()->GetRenderAccessibility()) {
    return;
  }
  if (features::IsAccessibilityAsyncActionsEnabled() && plugin_container_) {
    SchedulePendingAccessibilityLoad(always_load_or_reload_accessibility);
    return;
  }
  if (UpdateDependentObjects(/*set_this=*/true)) {
    always_load_or_reload_accessibility
        ? action_handler_->LoadOrReloadAccessibility()
        : action_handler_->EnableAccessibility();
  }
}

void PdfAccessibilityTree::MarkPluginContainerDirty() {
  // Might be nullptr within tests.
  if (!plugin_container_) {
    CHECK_IS_TEST();
    return;
  }

  if (auto obj = GetPluginContainerAXObject()) {
    obj->AddDirtyObjectToSerializationQueue(ax::mojom::EventFrom::kNone,
                                            ax::mojom::Action::kNone,
                                            std::vector<ui::AXEventIntent>());
  }
}

bool PdfAccessibilityTree::UpdateDependentObjects(bool set_this) {
  // TODO(accessibility): remove this dependency.
  content::RenderAccessibility* render_accessibility =
      render_frame() ? render_frame()->GetRenderAccessibility() : nullptr;

  if (!set_this) {
    if (render_accessibility) {
      render_accessibility->SetPluginAXTreeActionTargetAdapter(nullptr);
    }
    if (plugin_container_) {
      if (blink::WebDocument document = plugin_container_->GetDocument();
          !document.IsNull()) {
        blink::WebAXObject::ClearPluginTreeSourceIfMatches(document, this);
      }
    } else if (!force_plugin_ax_object_for_testing_.IsDetached()) {
      force_plugin_ax_object_for_testing_.SetPluginTreeSource(nullptr);
    }
    return false;
  }

  auto obj = GetPluginContainerAXObject();
  if (!render_accessibility || !obj) {
    return false;
  }
  render_accessibility->SetPluginAXTreeActionTargetAdapter(this);
  obj->SetPluginTreeSource(this);
  return true;
}

std::optional<chrome_pdf::PageCharacterIndex>
PdfAccessibilityTree::GetPageCharacterIndex(int32_t ax_node_id,
                                            uint32_t char_offset) const {
  const ui::AXNode* node = GetFromId(ax_node_id);
  if (!node) {
    return std::nullopt;
  }
  const int text_length = node->GetTextContentLengthUTF16();
  if (text_length < 0 || char_offset > static_cast<uint32_t>(text_length)) {
    return std::nullopt;
  }
  return FindCharacterOffset(*node, char_offset);
}

void PdfAccessibilityTree::BindAccessibility(
    mojo::PendingAssociatedReceiver<mojom::PdfAccessibility> receiver) {
  accessibility_receiver_.reset();
  accessibility_receiver_.Bind(std::move(receiver));
}

void PdfAccessibilityTree::ForcePluginAXObjectForTesting(
    const blink::WebAXObject& obj) {
  CHECK_IS_TEST();
  force_plugin_ax_object_for_testing_ = obj;
  UpdateDependentObjects(/*set_this=*/true);
}

}  // namespace pdf
