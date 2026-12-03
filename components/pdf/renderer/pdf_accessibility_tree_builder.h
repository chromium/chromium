// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_TREE_BUILDER_H_
#define COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_TREE_BUILDER_H_

#include <map>
#include <optional>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "components/pdf/renderer/pdf_accessibility_table_detector.h"
#include "components/pdf/renderer/pdf_accessibility_tree.h"
#include "pdf/accessibility_structs.h"
#include "pdf/page_character_index.h"
#include "third_party/blink/public/web/web_ax_object.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"

namespace blink {
class WebAXObject;
}

namespace ui {
struct AXNodeData;
}

namespace pdf {

class PdfAccessibilityTreeBuilder {
 public:
  PdfAccessibilityTreeBuilder(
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
      std::map<int32_t, PdfAccessibilityTree::ImageInfo>*
          node_id_to_image_info);

  PdfAccessibilityTreeBuilder(const PdfAccessibilityTreeBuilder&) = delete;
  PdfAccessibilityTreeBuilder& operator=(const PdfAccessibilityTreeBuilder&) =
      delete;
  ~PdfAccessibilityTreeBuilder();

  static bool AreStylesEquivalent(
      const chrome_pdf::AccessibilityTextStyleInfo& style1,
      const chrome_pdf::AccessibilityTextStyleInfo& style2);

  static bool IsBoldStyle(const chrome_pdf::AccessibilityTextStyleInfo& style);
  static float GetFontWeight(
      const chrome_pdf::AccessibilityTextStyleInfo& style);

  void BuildPageTree();

  // Accessors for tree builders.
  bool mark_headings_using_heuristic() const {
    return mark_headings_using_heuristic_;
  }
  ui::AXNodeData* page_node() const { return page_node_; }
  const std::vector<chrome_pdf::AccessibilityTextRunInfo>& text_runs() const {
    return split_result_.text_runs.empty() ? *text_runs_
                                           : split_result_.text_runs;
  }
  const std::vector<chrome_pdf::AccessibilityCharInfo>& chars() const {
    return *chars_;
  }
  const std::vector<uint32_t>& text_run_start_indices() const {
    return text_run_start_indices_;
  }
  const std::vector<chrome_pdf::AccessibilityLinkInfo>& links() const {
    return *links_;
  }
  const std::vector<chrome_pdf::AccessibilityImageInfo>& images() const {
    return *images_;
  }
  const std::vector<chrome_pdf::AccessibilityHighlightInfo>& highlights()
      const {
    return *highlights_;
  }
  const std::vector<chrome_pdf::AccessibilityFormGraphicInfo>& graphics()
      const {
    return *graphics_;
  }
  const std::vector<RulingLine>& ruling_lines() const { return ruling_lines_; }
  // Size limits exceeded while finding the page's line segments and filled
  // rectangles.
  const chrome_pdf::AccessibilitySegmentLimitsExceeded&
  segment_limits_exceeded() const {
    return segment_limits_exceeded_;
  }
  // Time spent finding ruling lines and splitting text runs at them.
  base::TimeDelta table_preprocessing_time() const {
    return table_preprocessing_time_;
  }
  uint32_t page_index() const { return page_index_; }

  // Node creation methods used by tree builders.
  ui::AXNodeData* CreateAndAppendNode(ax::mojom::Role role,
                                      ax::mojom::Restriction restriction);
  ui::AXNodeData* CreateStaticTextNode(
      const chrome_pdf::PageCharacterIndex& page_char_index);
  ui::AXNodeData* CreateStaticTextNodeWithStyle(
      const chrome_pdf::PageCharacterIndex& page_char_index,
      const chrome_pdf::AccessibilityTextStyleInfo& style);
  ui::AXNodeData* CreateInlineTextBoxNode(
      const chrome_pdf::AccessibilityTextRunInfo& text_run,
      const chrome_pdf::PageCharacterIndex& page_char_index);
  ui::AXNodeData* CreateLinkNode(const chrome_pdf::AccessibilityLinkInfo& link);
  ui::AXNodeData* CreateImageNode(
      const chrome_pdf::AccessibilityImageInfo& image);
  ui::AXNodeData* CreateHighlightNode(
      const chrome_pdf::AccessibilityHighlightInfo& highlight);
  ui::AXNodeData* CreatePopupNoteNode(
      const chrome_pdf::AccessibilityHighlightInfo& highlight);
#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  ui::AXNodeData* CreateOcrWrapperNode(const gfx::PointF& position, bool start);
#endif

 private:
  void AddFontWeightAttributes(
      const chrome_pdf::AccessibilityTextStyleInfo& style,
      ui::AXNodeData* ax_node_data);
  void AddWordStartsAndEnds(ui::AXNodeData* inline_text_box);
  ui::AXNodeData* CreateStaticTextNode();

  // Names each heading on this page from the text of its static text
  // descendants, including text nested in links and highlights.
  //
  // Per the ARIA specification, `role=heading` declares
  // `nameFrom: [contents, author]` with `nameRequired: true`. Nothing
  // downstream computes names from contents for PDF nodes, so it is done here
  // once the page tree is complete.
  void NameHeadingsFromContents();

  const bool mark_headings_using_heuristic_;
  const chrome_pdf::AccessibilitySegmentLimitsExceeded segment_limits_exceeded_;

  // Each member through `graphics_` may be initialized from the ones before it,
  // so keep them in this order.
  //
  // Whether `BuildPageTree()` uses the structure tree instead of heuristics.
  const bool use_structure_mode_;
  // Times heuristic page setup and tree building, from `ruling_lines_` through
  // `NameHeadingsFromContents()`. Unset in structure tree mode.
  const std::optional<base::ElapsedTimer> heuristic_build_timer_;
  // Starts before `ruling_lines_` to time the work through
  // `split_page_objects_`.
  const base::ElapsedTimer table_preprocessing_timer_;
  // Only extracted in heuristic mode, since the structure tree refers to text
  // runs that must not change.
  const std::vector<RulingLine> ruling_lines_;
  // Text runs split at vertical lines in `ruling_lines_`, such as table column
  // dividers. `split_result_.text_runs` is used in place of `text_runs_` if not
  // empty.
  const SplitTextRunsResult split_result_;
  const std::vector<uint32_t> text_run_start_indices_;
  // Copies of the links, images, highlights, and graphics with text run indices
  // remapped to `split_result_.text_runs`, or unset if no run was split. All
  // other fields are left empty. `links_` through `graphics_` refer to these if
  // set.
  const std::optional<chrome_pdf::AccessibilityPageObjects> split_page_objects_;
  const base::TimeDelta table_preprocessing_time_;
  const raw_ref<const std::vector<chrome_pdf::AccessibilityTextRunInfo>>
      text_runs_;
  const raw_ref<const std::vector<chrome_pdf::AccessibilityCharInfo>> chars_;
  const raw_ref<const std::vector<chrome_pdf::AccessibilityLinkInfo>> links_;
  const raw_ref<const std::vector<chrome_pdf::AccessibilityImageInfo>> images_;
  const raw_ref<const std::vector<chrome_pdf::AccessibilityHighlightInfo>>
      highlights_;
  const raw_ref<const std::vector<chrome_pdf::AccessibilityFormGraphicInfo>>
      graphics_;
  const raw_ptr<const chrome_pdf::AccessibilityStructureElement>
      page_structure_tree_;

  uint32_t page_index_;
  raw_ptr<ui::AXNodeData> root_node_;
  raw_ptr<ui::AXNodeData> page_node_;
  raw_ptr<blink::WebAXObject> container_obj_;
  raw_ptr<std::vector<std::unique_ptr<ui::AXNodeData>>> nodes_;
  // Index in `nodes_` of this page's first node.
  const size_t first_node_index_;
  raw_ptr<std::map<int32_t, chrome_pdf::PageCharacterIndex>>
      node_id_to_page_char_index_;
  raw_ptr<std::map<int32_t, PdfAccessibilityTree::AnnotationInfo>>
      node_id_to_annotation_info_;
  raw_ptr<std::map<int32_t, PdfAccessibilityTree::ImageInfo>>
      node_id_to_image_info_;
};

}  // namespace pdf

#endif  // COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_TREE_BUILDER_H_
