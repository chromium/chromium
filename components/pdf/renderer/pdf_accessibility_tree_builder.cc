// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/pdf/renderer/pdf_accessibility_tree_builder.h"

#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/i18n/break_iterator.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "components/pdf/renderer/pdf_accessibility_table_detector.h"
#include "components/pdf/renderer/pdf_accessibility_tree_builder_heuristic.h"
#include "components/pdf/renderer/pdf_accessibility_tree_builder_structure.h"
#include "components/strings/grit/components_strings.h"
#include "pdf/accessibility_structs.h"
#include "pdf/page_character_index.h"
#include "services/strings/grit/services_strings.h"
#include "third_party/blink/public/web/web_ax_object.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/strings/grit/auto_image_annotation_strings.h"

namespace {

// The upper (exclusive) bound for valid 7-bit ASCII code points [0, 127].
constexpr uint32_t kMaxAsciiCodePoint = 128;

bool IsAsciiWhitespace(uint32_t char_code) {
  return char_code < kMaxAsciiCodePoint &&
         base::IsAsciiWhitespace(static_cast<char>(char_code));
}

// Returns the starting character index for each of `text_runs`.
std::vector<uint32_t> GetTextRunStartIndices(
    const std::vector<chrome_pdf::AccessibilityTextRunInfo>& text_runs) {
  std::vector<uint32_t> start_indices;
  start_indices.reserve(text_runs.size());
  uint32_t current_index = 0;
  for (const auto& run : text_runs) {
    start_indices.push_back(current_index);
    current_index += run.len;
  }
  return start_indices;
}

// Returns copies of the annotations in `page_objects` with text run indices
// remapped to `result.text_runs`, or `std::nullopt` if no run was split.
std::optional<chrome_pdf::AccessibilityPageObjects> GetSplitPageObjects(
    const pdf::SplitTextRunsResult& result,
    const chrome_pdf::AccessibilityPageObjects& page_objects) {
  if (!features::IsPdfAccessibilityHeuristicEnhancementsEnabled() ||
      result.text_runs.empty()) {
    return std::nullopt;
  }
  chrome_pdf::AccessibilityPageObjects split_page_objects;
  split_page_objects.links = page_objects.links;
  split_page_objects.images = page_objects.images;
  split_page_objects.highlights = page_objects.highlights;
  split_page_objects.graphics = page_objects.graphics;
  pdf::RemapTextRunIndices(result.first_split_run_indices, split_page_objects);
  return split_page_objects;
}

// Holds sanitized text and corresponding character offsets for a text run.
struct ProcessedTextRun {
  std::string chars_utf8;
  std::vector<int32_t> char_offsets;
};

ProcessedTextRun ProcessTextRunChars(
    const chrome_pdf::AccessibilityTextRunInfo& text_run,
    const std::vector<chrome_pdf::AccessibilityCharInfo>& chars,
    uint32_t char_index) {
  CHECK_LE(char_index + text_run.len, chars.size());
  ProcessedTextRun result;
  const bool is_pdf_enhancements_enabled =
      features::IsPdfAccessibilityHeuristicEnhancementsEnabled();

  // Find the start index of any trailing whitespace in the text run.
  uint32_t trailing_whitespace_start = text_run.len;
  if (is_pdf_enhancements_enabled) {
    while (trailing_whitespace_start > 0) {
      uint32_t char_code =
          chars[char_index + trailing_whitespace_start - 1].unicode_character;
      if (!IsAsciiWhitespace(char_code)) {
        break;
      }
      --trailing_whitespace_start;
    }
  }

  double offset = 0.0;
  for (uint32_t i = 0; i < text_run.len; ++i) {
    uint32_t char_code = chars[char_index + i].unicode_character;
    bool is_ascii_space = IsAsciiWhitespace(char_code);

    // Ignore non-whitespace control characters (e.g. for words split across a
    // visual line in the PDF).
    if (is_pdf_enhancements_enabled && base::IsUnicodeControl(char_code) &&
        !is_ascii_space) {
      continue;
    }

    // Replace trailing non-space whitespace (such as '\r' or '\n') with a space
    // ' '. Collapse consecutive converted spaces (e.g. '\r\n') so extra spaces
    // are not introduced between lines.
    bool should_collapse = is_pdf_enhancements_enabled && is_ascii_space &&
                           char_code != ' ' && i >= trailing_whitespace_start;
    if (should_collapse) {
      if (!result.chars_utf8.empty() && result.chars_utf8.back() == ' ') {
        // Accumulate width for skipped characters so character bounds stay
        // aligned.
        offset += chars[char_index + i].char_width;
        continue;
      }
      char_code = ' ';
    }

    // Convert character code to UTF-8 string representation.
    base::WriteUnicodeCharacter(static_cast<base_icu::UChar32>(char_code),
                                &result.chars_utf8);
    // Accumulate total character offset width and store rounded pixel position.
    offset += chars[char_index + i].char_width;
    result.char_offsets.push_back(std::floor(offset));
  }
  return result;
}

bool IsTextRenderModeFill(const chrome_pdf::AccessibilityTextRenderMode& mode) {
  switch (mode) {
    case chrome_pdf::AccessibilityTextRenderMode::kFill:
    case chrome_pdf::AccessibilityTextRenderMode::kFillStroke:
    case chrome_pdf::AccessibilityTextRenderMode::kFillClip:
    case chrome_pdf::AccessibilityTextRenderMode::kFillStrokeClip:
      return true;
    default:
      return false;
  }
}

bool IsTextRenderModeStroke(
    const chrome_pdf::AccessibilityTextRenderMode& mode) {
  switch (mode) {
    case chrome_pdf::AccessibilityTextRenderMode::kStroke:
    case chrome_pdf::AccessibilityTextRenderMode::kFillStroke:
    case chrome_pdf::AccessibilityTextRenderMode::kStrokeClip:
    case chrome_pdf::AccessibilityTextRenderMode::kFillStrokeClip:
      return true;
    default:
      return false;
  }
}

constexpr int kStandardBoldValue = 700;
constexpr int kMaxValidBoldValue = 900;
bool IsValidFontWeight(float font_weight) {
  if (!features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    return true;
  }
  return font_weight <= kMaxValidBoldValue && font_weight >= 0;
}

// Appends, in tree order, the names of the static text nodes under `node`.
// Popup notes are skipped since their text is not part of the page content.
void AppendStaticTextDescendants(
    const ui::AXNodeData& node,
    const base::flat_map<ui::AXNodeID, const ui::AXNodeData*>& nodes_by_id,
    std::string& text) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  for (ui::AXNodeID child_id : node.child_ids) {
    auto it = nodes_by_id.find(child_id);
    if (it == nodes_by_id.end()) {
      continue;
    }
    const ui::AXNodeData& child = *it->second;
    if (child.role == ax::mojom::Role::kStaticText &&
        child.HasStringAttribute(ax::mojom::StringAttribute::kName)) {
      text += child.GetStringAttribute(ax::mojom::StringAttribute::kName);
    } else if (child.role != ax::mojom::Role::kNote) {
      AppendStaticTextDescendants(child, nodes_by_id, text);
    }
  }
}

bool ShouldUseStructureMode(
    const chrome_pdf::AccessibilityStructureElement* page_structure_tree) {
  return page_structure_tree &&
         pdf::PdfAccessibilityTreeBuilderStructure::StructureTreeHasContent(
             page_structure_tree);
}

std::vector<pdf::RulingLine> GetRulingLines(
    const chrome_pdf::AccessibilityPageObjects& page_objects,
    bool use_structure_mode) {
  return features::IsPdfAccessibilityHeuristicEnhancementsEnabled() &&
                 !use_structure_mode
             ? pdf::ExtractRulingLines(page_objects.line_segments,
                                       page_objects.filled_rects)
             : std::vector<pdf::RulingLine>();
}

}  // namespace

namespace pdf {

PdfAccessibilityTreeBuilder::PdfAccessibilityTreeBuilder(
    bool mark_headings_using_heuristic,
    const std::vector<chrome_pdf::AccessibilityTextRunInfo>& text_runs,
    const std::vector<chrome_pdf::AccessibilityCharInfo>& chars,
    const chrome_pdf::AccessibilityPageObjects& page_objects,
    const chrome_pdf::AccessibilityPageInfo& page_info,
    uint32_t page_index,
    const chrome_pdf::AccessibilityStructureElement* page_structure_tree,
    ui::AXNodeData* root_node,
    blink::WebAXObject* container_obj,
    std::vector<std::unique_ptr<ui::AXNodeData>>* nodes,
    std::map<int32_t, chrome_pdf::PageCharacterIndex>*
        node_id_to_page_char_index,
    std::map<int32_t, PdfAccessibilityTree::AnnotationInfo>*
        node_id_to_annotation_info,
    std::map<int32_t, PdfAccessibilityTree::ImageInfo>* node_id_to_image_info)
    : mark_headings_using_heuristic_(mark_headings_using_heuristic),
      segment_limits_exceeded_(page_objects.segment_limits_exceeded),
      // Use structure tree mode if a structure tree exists. Structure tree mode
      // preserves semantic structure from the PDF's tags and inserts any
      // unassociated text runs as additional content. Fall back to heuristic
      // mode only when no structure tree is available.
      use_structure_mode_(ShouldUseStructureMode(page_structure_tree)),
      heuristic_build_timer_(
          use_structure_mode_
              ? std::nullopt
              : std::optional<base::ElapsedTimer>(std::in_place)),
      ruling_lines_(GetRulingLines(page_objects, use_structure_mode_)),
      split_result_(
          SplitTextRunsAtVerticalDividers(ruling_lines_, chars, text_runs)),
      text_run_start_indices_(GetTextRunStartIndices(
          split_result_.text_runs.empty() ? text_runs
                                          : split_result_.text_runs)),
      split_page_objects_(GetSplitPageObjects(split_result_, page_objects)),
      table_preprocessing_time_(table_preprocessing_timer_.Elapsed()),
      text_runs_(text_runs),
      chars_(chars),
      links_(split_page_objects_ ? split_page_objects_->links
                                 : page_objects.links),
      images_(split_page_objects_ ? split_page_objects_->images
                                  : page_objects.images),
      highlights_(split_page_objects_ ? split_page_objects_->highlights
                                      : page_objects.highlights),
      graphics_(split_page_objects_ ? split_page_objects_->graphics
                                    : page_objects.graphics),
      page_structure_tree_(page_structure_tree),
      page_index_(page_index),
      root_node_(root_node),
      container_obj_(container_obj),
      nodes_(nodes),
      first_node_index_(nodes->size()),
      node_id_to_page_char_index_(node_id_to_page_char_index),
      node_id_to_annotation_info_(node_id_to_annotation_info),
      node_id_to_image_info_(node_id_to_image_info) {
  page_node_ = CreateAndAppendNode(ax::mojom::Role::kRegion,
                                   ax::mojom::Restriction::kReadOnly);
  page_node_->AddStringAttribute(
      ax::mojom::StringAttribute::kName,
      l10n_util::GetPluralStringFUTF8(IDS_PDF_PAGE_INDEX, page_index + 1));
  page_node_->AddBoolAttribute(ax::mojom::BoolAttribute::kIsPageBreakingObject,
                               true);
  page_node_->relative_bounds.bounds = gfx::RectF(page_info.bounds);
  root_node_->relative_bounds.bounds.Union(page_node_->relative_bounds.bounds);
  root_node_->child_ids.push_back(page_node_->id);
}

PdfAccessibilityTreeBuilder::~PdfAccessibilityTreeBuilder() = default;

void PdfAccessibilityTreeBuilder::BuildPageTree() {
  VLOG(1) << "PDF page " << page_index_ << ": "
          << (use_structure_mode_ ? "structure tree" : "heuristic") << " mode";

  if (use_structure_mode_) {
    PdfAccessibilityTreeBuilderStructure(*this, page_structure_tree_)
        .BuildPageTree();
  } else {
    PdfAccessibilityTreeBuilderHeuristic(*this).BuildPageTree();
  }

  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    NameHeadingsFromContents();
  }

  if (heuristic_build_timer_.has_value()) {
    base::UmaHistogramMicrosecondsTimes(
        "Accessibility.PDF.Heuristic.BuildPageTreeTime2",
        heuristic_build_timer_->Elapsed());
  }
}

void PdfAccessibilityTreeBuilder::AddWordStartsAndEnds(
    ui::AXNodeData* inline_text_box) {
  std::u16string text =
      inline_text_box->GetString16Attribute(ax::mojom::StringAttribute::kName);
  base::i18n::BreakIterator iter(text, base::i18n::BreakIterator::BREAK_WORD);
  if (!iter.Init()) {
    return;
  }

  std::vector<int32_t> word_starts;
  std::vector<int32_t> word_ends;
  while (iter.Advance()) {
    if (iter.IsWord()) {
      word_starts.push_back(iter.prev());
      word_ends.push_back(iter.pos());
    }
  }
  inline_text_box->AddIntListAttribute(ax::mojom::IntListAttribute::kWordStarts,
                                       word_starts);
  inline_text_box->AddIntListAttribute(ax::mojom::IntListAttribute::kWordEnds,
                                       word_ends);
}

ui::AXNodeData* PdfAccessibilityTreeBuilder::CreateAndAppendNode(
    ax::mojom::Role role,
    ax::mojom::Restriction restriction) {
  std::unique_ptr<ui::AXNodeData> node = std::make_unique<ui::AXNodeData>();
  node->id = container_obj_->GenerateAXID();
  node->role = role;
  node->SetRestriction(restriction);

  // All nodes have coordinates relative to the root node.
  if (root_node_) {
    node->relative_bounds.offset_container_id = root_node_->id;
  }

  ui::AXNodeData* node_ptr = node.get();
  nodes_->push_back(std::move(node));

  return node_ptr;
}

ui::AXNodeData* PdfAccessibilityTreeBuilder::CreateStaticTextNode() {
  ui::AXNodeData* static_text_node = CreateAndAppendNode(
      ax::mojom::Role::kStaticText, ax::mojom::Restriction::kReadOnly);
  static_text_node->SetNameFrom(ax::mojom::NameFrom::kContents);
  return static_text_node;
}

ui::AXNodeData* PdfAccessibilityTreeBuilder::CreateStaticTextNode(
    const chrome_pdf::PageCharacterIndex& page_char_index) {
  ui::AXNodeData* static_text_node = CreateStaticTextNode();
  node_id_to_page_char_index_->emplace(static_text_node->id, page_char_index);
  return static_text_node;
}

// static
bool PdfAccessibilityTreeBuilder::AreStylesEquivalent(
    const chrome_pdf::AccessibilityTextStyleInfo& style1,
    const chrome_pdf::AccessibilityTextStyleInfo& style2) {
  return style1.is_italic == style2.is_italic &&
         style1.font_weight == style2.font_weight;
}

// static
bool PdfAccessibilityTreeBuilder::IsBoldStyle(
    const chrome_pdf::AccessibilityTextStyleInfo& style) {
  return IsValidFontWeight(style.font_weight) &&
         style.font_weight >= kStandardBoldValue;
}

// static
float PdfAccessibilityTreeBuilder::GetFontWeight(
    const chrome_pdf::AccessibilityTextStyleInfo& style) {
  return IsValidFontWeight(style.font_weight) ? style.font_weight : 0.0f;
}

void PdfAccessibilityTreeBuilder::NameHeadingsFromContents() {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  auto page_nodes = base::span(*nodes_).subspan(first_node_index_);

  const auto nodes_by_id =
      base::MakeFlatMap<ui::AXNodeID, const ui::AXNodeData*>(
          page_nodes, /*comp=*/{},
          [](const std::unique_ptr<ui::AXNodeData>& node) {
            return std::make_pair(node->id, node.get());
          });

  for (const std::unique_ptr<ui::AXNodeData>& node : page_nodes) {
    if (node->role != ax::mojom::Role::kHeading) {
      continue;
    }

    std::string text;
    AppendStaticTextDescendants(*node, nodes_by_id, text);

    // Text runs routinely carry padding spaces used for glyph positioning. They
    // belong in the text, but in a name they only add silence when a screen
    // reader announces the heading.
    base::TrimWhitespaceASCII(text, base::TRIM_ALL, &text);
    if (text.empty()) {
      continue;
    }

    node->SetNameFrom(ax::mojom::NameFrom::kContents);
    node->SetNameChecked(text);
  }
}

void PdfAccessibilityTreeBuilder::AddFontWeightAttributes(
    const chrome_pdf::AccessibilityTextStyleInfo& style,
    ui::AXNodeData* ax_node_data) {
  if (IsBoldStyle(style)) {
    ax_node_data->AddTextStyle(ax::mojom::TextStyle::kBold);
  }
  ax_node_data->AddFloatAttribute(ax::mojom::FloatAttribute::kFontWeight,
                                  GetFontWeight(style));
}

ui::AXNodeData* PdfAccessibilityTreeBuilder::CreateStaticTextNodeWithStyle(
    const chrome_pdf::PageCharacterIndex& page_char_index,
    const chrome_pdf::AccessibilityTextStyleInfo& style) {
  ui::AXNodeData* static_text_node = CreateStaticTextNode(page_char_index);
  if (style.is_italic) {
    static_text_node->AddTextStyle(ax::mojom::TextStyle::kItalic);
  }
  AddFontWeightAttributes(style, static_text_node);

  return static_text_node;
}

ui::AXNodeData* PdfAccessibilityTreeBuilder::CreateInlineTextBoxNode(
    const chrome_pdf::AccessibilityTextRunInfo& text_run,
    const chrome_pdf::PageCharacterIndex& page_char_index) {
  ui::AXNodeData* inline_text_box_node = CreateAndAppendNode(
      ax::mojom::Role::kInlineTextBox, ax::mojom::Restriction::kReadOnly);
  inline_text_box_node->SetNameFrom(ax::mojom::NameFrom::kContents);

  ProcessedTextRun processed_text =
      ProcessTextRunChars(text_run, *chars_, page_char_index.char_index);
  inline_text_box_node->AddStringAttribute(ax::mojom::StringAttribute::kName,
                                           processed_text.chars_utf8);
  inline_text_box_node->AddIntAttribute(
      ax::mojom::IntAttribute::kTextDirection,
      static_cast<uint32_t>(text_run.direction));
  inline_text_box_node->AddStringAttribute(
      ax::mojom::StringAttribute::kFontFamily, text_run.style.font_name);
  inline_text_box_node->AddFloatAttribute(ax::mojom::FloatAttribute::kFontSize,
                                          text_run.style.font_size);
  AddFontWeightAttributes(text_run.style, inline_text_box_node);
  if (text_run.style.is_italic) {
    inline_text_box_node->AddTextStyle(ax::mojom::TextStyle::kItalic);
  }
  if (IsTextRenderModeFill(text_run.style.render_mode)) {
    inline_text_box_node->AddIntAttribute(ax::mojom::IntAttribute::kColor,
                                          text_run.style.fill_color);
  } else if (IsTextRenderModeStroke(text_run.style.render_mode)) {
    inline_text_box_node->AddIntAttribute(ax::mojom::IntAttribute::kColor,
                                          text_run.style.stroke_color);
  }

  inline_text_box_node->relative_bounds.bounds =
      text_run.bounds + page_node_->relative_bounds.bounds.OffsetFromOrigin();
  inline_text_box_node->AddIntListAttribute(
      ax::mojom::IntListAttribute::kCharacterOffsets,
      processed_text.char_offsets);
  AddWordStartsAndEnds(inline_text_box_node);
  node_id_to_page_char_index_->emplace(inline_text_box_node->id,
                                       page_char_index);
  return inline_text_box_node;
}

ui::AXNodeData* PdfAccessibilityTreeBuilder::CreateLinkNode(
    const chrome_pdf::AccessibilityLinkInfo& link) {
  ui::AXNodeData* link_node = CreateAndAppendNode(
      ax::mojom::Role::kLink, ax::mojom::Restriction::kReadOnly);

  link_node->AddStringAttribute(ax::mojom::StringAttribute::kUrl, link.url);
  link_node->AddStringAttribute(ax::mojom::StringAttribute::kName,
                                std::string());
  link_node->relative_bounds.bounds = link.bounds;
  link_node->SetDefaultActionVerb(ax::mojom::DefaultActionVerb::kJump);
  node_id_to_annotation_info_->emplace(
      link_node->id,
      PdfAccessibilityTree::AnnotationInfo(page_index_, link.index_in_page));

  return link_node;
}

ui::AXNodeData* PdfAccessibilityTreeBuilder::CreateImageNode(
    const chrome_pdf::AccessibilityImageInfo& image) {
  ui::AXNodeData* image_node = CreateAndAppendNode(
      ax::mojom::Role::kImage, ax::mojom::Restriction::kReadOnly);

  if (image.alt_text.empty()) {
    image_node->AddStringAttribute(
        ax::mojom::StringAttribute::kName,
        l10n_util::GetStringUTF8(IDS_AX_UNLABELED_IMAGE_ROLE_DESCRIPTION));
  } else {
    image_node->AddStringAttribute(ax::mojom::StringAttribute::kName,
                                   image.alt_text);
  }
  image_node->relative_bounds.bounds = image.bounds;
  node_id_to_image_info_->emplace(
      image_node->id,
      PdfAccessibilityTree::ImageInfo{page_index_, image.page_object_index});
  return image_node;
}

ui::AXNodeData* PdfAccessibilityTreeBuilder::CreateHighlightNode(
    const chrome_pdf::AccessibilityHighlightInfo& highlight) {
  ui::AXNodeData* highlight_node =
      CreateAndAppendNode(ax::mojom::Role::kPdfActionableHighlight,
                          ax::mojom::Restriction::kReadOnly);

  highlight_node->AddStringAttribute(
      ax::mojom::StringAttribute::kRoleDescription,
      l10n_util::GetStringUTF8(IDS_AX_ROLE_DESCRIPTION_PDF_HIGHLIGHT));
  highlight_node->AddStringAttribute(ax::mojom::StringAttribute::kName,
                                     std::string());
  highlight_node->relative_bounds.bounds = highlight.bounds;
  highlight_node->AddIntAttribute(ax::mojom::IntAttribute::kBackgroundColor,
                                  highlight.color);

  return highlight_node;
}

ui::AXNodeData* PdfAccessibilityTreeBuilder::CreatePopupNoteNode(
    const chrome_pdf::AccessibilityHighlightInfo& highlight) {
  ui::AXNodeData* popup_note_node = CreateAndAppendNode(
      ax::mojom::Role::kNote, ax::mojom::Restriction::kReadOnly);

  popup_note_node->AddStringAttribute(
      ax::mojom::StringAttribute::kRoleDescription,
      l10n_util::GetStringUTF8(IDS_AX_ROLE_DESCRIPTION_PDF_POPUP_NOTE));
  popup_note_node->relative_bounds.bounds = highlight.bounds;

  ui::AXNodeData* static_popup_note_text_node = CreateAndAppendNode(
      ax::mojom::Role::kStaticText, ax::mojom::Restriction::kReadOnly);

  static_popup_note_text_node->SetNameFrom(ax::mojom::NameFrom::kContents);
  static_popup_note_text_node->AddStringAttribute(
      ax::mojom::StringAttribute::kName, highlight.note_text);
  static_popup_note_text_node->relative_bounds.bounds = highlight.bounds;

  popup_note_node->child_ids.push_back(static_popup_note_text_node->id);

  return popup_note_node;
}

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
ui::AXNodeData* PdfAccessibilityTreeBuilder::CreateOcrWrapperNode(
    const gfx::PointF& position,
    bool start) {
  ui::AXNodeData* wrapper_node = CreateAndAppendNode(
      start ? ax::mojom::Role::kBanner : ax::mojom::Role::kContentInfo,
      ax::mojom::Restriction::kReadOnly);
  wrapper_node->relative_bounds.bounds = gfx::RectF(position, gfx::SizeF(1, 1));

  ui::AXNodeData* text_node = CreateStaticTextNode();
  text_node->SetNameChecked(l10n_util::GetStringUTF8(
      start ? IDS_PDF_OCR_RESULT_BEGIN : IDS_PDF_OCR_RESULT_END));
  text_node->relative_bounds.bounds = wrapper_node->relative_bounds.bounds;
  wrapper_node->child_ids.push_back(text_node->id);
  return wrapper_node;
}
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)

}  // namespace pdf
