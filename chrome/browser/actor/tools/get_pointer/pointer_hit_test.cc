// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/get_pointer/pointer_hit_test.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/containers/adapters.h"
#include "base/containers/span.h"
#include "base/memory/stack_allocated.h"
#include "base/strings/string_util.h"
#include "components/optimization_guide/content/browser/page_content_proto_util.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"

namespace actor {

namespace {

using optimization_guide::proto::AnnotatedPageContent;
using optimization_guide::proto::ContentAttributes;
using optimization_guide::proto::ContentNode;

// Enough to recognize the element by; the page content has the rest.
constexpr size_t kMaxTextBytes = 128;

// A plain container that covers more than this fraction of the viewport is
// the page's background. Pointing at one that big is pointing at empty space
// in a wrapper for the page's layout, and describing the wrapper would pass
// off the start of the page's text as the thing pointed at. A smaller one,
// e.g. a card or a sidebar, can be what the user means. Half is a judgment,
// not a measurement: what fills most of the viewport is the page rather than
// a thing on it. To be tuned once there are evals of the tool.
constexpr double kBackgroundViewportFraction = 0.5;
// Minimum fraction of the requested area that a node must cover to be chosen
// over falling back to the centroid hit test, tolerating minor gesture
// overshoot past an element's edges without matching unrelated neighbors.
constexpr double kMinAreaEnclosureFraction = 0.70;

// Returns the start of the text of `root` and its descendants, in document
// order, leaving out that of frames of other origins. Iterative because the
// tree comes from a renderer and may be deep.
std::string CollectText(const ContentNode& root,
                        const AnnotatedPageContent& page_content) {
  std::string text;
  std::vector<const ContentNode*> stack = {&root};
  while (!stack.empty() && text.size() < kMaxTextBytes) {
    const ContentNode* node = stack.back();
    stack.pop_back();
    if (IsCrossOriginFrame(*node, page_content)) {
      continue;
    }
    const ContentAttributes& attributes = node->content_attributes();
    std::string_view raw_piece;
    if (attributes.has_text_data()) {
      raw_piece = attributes.text_data().text_content();
    } else if (attributes.has_image_data()) {
      raw_piece = attributes.image_data().image_caption();
    }
    // Text nodes come with the whitespace around them, which must not count
    // towards the limit.
    const std::string piece = base::CollapseWhitespaceASCII(
        raw_piece, /*trim_sequences_with_line_breaks=*/false);
    if (!piece.empty()) {
      if (!text.empty()) {
        text += ' ';
      }
      text += piece;
    }
    for (const ContentNode& child : base::Reversed(node->children_nodes())) {
      stack.push_back(&child);
    }
  }
  return std::string(base::TruncateUTF8ToByteSize(text, kMaxTextBytes));
}

bool Contains(const optimization_guide::proto::BoundingRect& box,
              const gfx::Point& point) {
  return gfx::Rect(box.x(), box.y(), box.width(), box.height()).Contains(point);
}

// Whether `node` is laid out in fragments, as text that wraps over lines is,
// and `point` is in none of them. The node's box spans its lines from edge to
// edge, so `point` can be in the box and still be next to the node.
bool MissesFragments(const ContentNode& node, const gfx::Point& point) {
  const auto& fragments =
      node.content_attributes().geometry().fragment_visible_bounding_boxes();
  return !fragments.empty() &&
         std::ranges::none_of(fragments, [&](const auto& fragment) {
           return Contains(fragment, point);
         });
}

bool IsFrame(const ContentNode& node) {
  return node.content_attributes().attribute_type() ==
         optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME;
}

// Returns the frontmost child of `node` at `point`, if any. A child that is
// laid out in fragments is at the point only if one of them holds it.
const ContentNode* FrontmostChildAt(const ContentNode& node,
                                    const gfx::Point& point) {
  const ContentNode* front = nullptr;
  int front_z_order = 0;
  for (const ContentNode& child : node.children_nodes()) {
    const ContentAttributes& attributes = child.content_attributes();
    const auto& interaction_info = attributes.interaction_info();
    if (interaction_info.has_document_scoped_z_order() &&
        (!front ||
         interaction_info.document_scoped_z_order() > front_z_order) &&
        Contains(attributes.geometry().visible_bounding_box(), point) &&
        !MissesFragments(child, point)) {
      front = &child;
      front_z_order = interaction_info.document_scoped_z_order();
    }
  }
  return front;
}

// Returns the innermost link or form control at `point`, in device pixels, if
// any. `path` ends at the node that the page content's hit test found. For a
// link in running text that is the paragraph, or text near the link: the hit
// test goes by one box per node, and it has a block in front of the content of
// all the block's lines but the last.
//
// Only links and controls are looked for. For other content the innermost
// node is often a short run of text between two links, which says less about
// what the user means than the block that the hit test finds.
const ContentNode* FindControlAt(const std::vector<const ContentNode*>& path,
                                 const gfx::Point& point) {
  // Start at the node found, or above it if the point is only next to it, but
  // not above its document.
  size_t start = path.size() - 1;
  while (start > 0 && !IsFrame(*path[start - 1]) &&
         MissesFragments(*path[start], point)) {
    --start;
  }
  // Down through the frontmost child at the point, for as long as there is
  // one, but never into a frame: its content is another document.
  const ContentNode* control = nullptr;
  for (const ContentNode* node = path[start]; node && !IsFrame(*node);
       node = FrontmostChildAt(*node, point)) {
    const auto type = node->content_attributes().attribute_type();
    if (type == optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR ||
        type == optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL) {
      control = node;
    }
  }
  return control;
}

// Returns the link or form control that `target` is part of, if any, and
// `target` otherwise: the hit test finds the innermost node, e.g. a button's
// text, but the control is what the user means and what tools act on. Looks
// no further than `target`'s own document. When `point` is provided, a link or
// control that FindControlAt() finds at `point` comes first.
//
// `target` is looked for below `root`, without entering frames of other
// origins; returns nullptr if it is not found there.
const ContentNode* FindControlOrSelf(const ContentNode& root,
                                     const ContentNode& target,
                                     std::optional<gfx::Point> point,
                                     const AnnotatedPageContent& page_content) {
  // Depth-first, keeping the path from `root` to the node being visited.
  std::vector<const ContentNode*> path;
  std::vector<std::pair<const ContentNode*, size_t>> stack = {{&root, 0}};
  while (!stack.empty()) {
    const auto [node, depth] = stack.back();
    stack.pop_back();
    if (IsCrossOriginFrame(*node, page_content)) {
      continue;
    }
    path.resize(depth);
    path.push_back(node);
    if (node != &target) {
      for (const ContentNode& child : node->children_nodes()) {
        stack.emplace_back(&child, depth + 1);
      }
      continue;
    }
    if (point) {
      if (const ContentNode* control = FindControlAt(path, *point)) {
        return control;
      }
    }
    // TODO(crbug.com/596137853): `point` may be only next to `target`, where
    // `target` is a link or text that wraps. Start this walk where
    // FindControlAt() starts its own.
    for (const ContentNode* ancestor : base::Reversed(path)) {
      switch (ancestor->content_attributes().attribute_type()) {
        case optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR:
        case optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL:
          return ancestor;
        case optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME:
          // The rest of the path is in other documents.
          return &target;
        default:
          break;
      }
    }
    return &target;
  }
  return nullptr;
}

// Whether a node is the page's background rather than something on it: a
// document's root, or a plain container that spans most of the viewport, such
// as the body.
bool IsBackground(const ContentAttributes& attributes,
                  const ContentAttributes& viewport) {
  switch (attributes.attribute_type()) {
    case optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT:
      return true;
    case optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER: {
      const auto& box = attributes.geometry().visible_bounding_box();
      const auto& viewport_box = viewport.geometry().visible_bounding_box();
      const double area = 1.0 * box.width() * box.height();
      const double viewport_area =
          1.0 * viewport_box.width() * viewport_box.height();
      return attributes.label().empty() &&
             area > kBackgroundViewportFraction * viewport_area;
    }
    default:
      return false;
  }
}

// E.g. "image" for CONTENT_ATTRIBUTE_IMAGE.
std::string TypeName(const ContentAttributes& attributes) {
  const std::string& name =
      optimization_guide::proto::ContentAttributeType_Name(
          attributes.attribute_type());
  return base::ToLowerASCII(
      base::RemovePrefix(name, "CONTENT_ATTRIBUTE_").value_or(name));
}

struct AreaNodeMatch {
  const ContentNode* node = nullptr;
  std::string document_id;
  int z_order = std::numeric_limits<int>::min();
  double area = std::numeric_limits<double>::infinity();

  STACK_ALLOCATED();
};

// Computes the exact area of the union of `rects` so multi-line fragment boxes
// never double-count overlapping spans.
double UnionArea(base::span<const gfx::RectF> rects) {
  if (rects.empty()) {
    return 0.0;
  }
  if (rects.size() == 1u) {
    return static_cast<double>(rects[0].width()) * rects[0].height();
  }
  std::vector<float> xs;
  xs.reserve(rects.size() * 2);
  for (const gfx::RectF& rect : rects) {
    xs.push_back(rect.x());
    xs.push_back(rect.right());
  }
  std::ranges::sort(xs);
  xs.erase(std::unique(xs.begin(), xs.end()), xs.end());

  double total = 0.0;
  std::vector<std::pair<float, float>> y_spans;
  for (size_t i = 0; i + 1 < xs.size(); ++i) {
    const float x0 = xs[i];
    const float x1 = xs[i + 1];
    if (x1 <= x0) {
      continue;
    }
    y_spans.clear();
    for (const gfx::RectF& rect : rects) {
      if (rect.x() <= x0 && rect.right() >= x1 && rect.height() > 0) {
        y_spans.emplace_back(rect.y(), rect.bottom());
      }
    }
    if (y_spans.empty()) {
      continue;
    }
    std::ranges::sort(y_spans);
    double y_covered = 0.0;
    float cur_y0 = y_spans[0].first;
    float cur_y1 = y_spans[0].second;
    for (size_t j = 1; j < y_spans.size(); ++j) {
      if (y_spans[j].first <= cur_y1) {
        cur_y1 = std::max(cur_y1, y_spans[j].second);
      } else {
        y_covered += static_cast<double>(cur_y1) - cur_y0;
        cur_y0 = y_spans[j].first;
        cur_y1 = y_spans[j].second;
      }
    }
    y_covered += static_cast<double>(cur_y1) - cur_y0;
    total += (static_cast<double>(x1) - x0) * y_covered;
  }
  return total;
}

struct AreaOverlap {
  double node_area = 0.0;
  double overlap = 0.0;
};

// Computes a node's visible area and the fraction of `target_area` covered by
// its overlap with `area_px`, unioning multi-line fragments when present.
AreaOverlap ComputeNodeAreaOverlap(const ContentAttributes& attributes,
                                   const gfx::RectF& area_px,
                                   double target_area) {
  const auto& fragments =
      attributes.geometry().fragment_visible_bounding_boxes();
  if (!fragments.empty()) {
    std::vector<gfx::RectF> fragment_rects;
    std::vector<gfx::RectF> intersection_rects;
    fragment_rects.reserve(fragments.size());
    for (const auto& fragment : fragments) {
      if (fragment.width() <= 0 || fragment.height() <= 0) {
        continue;
      }
      const gfx::RectF rect(fragment.x(), fragment.y(), fragment.width(),
                            fragment.height());
      fragment_rects.push_back(rect);
      const gfx::RectF intersection = gfx::IntersectRects(rect, area_px);
      if (!intersection.IsEmpty()) {
        intersection_rects.push_back(intersection);
      }
    }
    const double node_area = UnionArea(fragment_rects);
    const double overlap =
        node_area > 0.0 ? UnionArea(intersection_rects) / target_area : 0.0;
    return {.node_area = node_area, .overlap = overlap};
  }
  const auto& box = attributes.geometry().visible_bounding_box();
  const gfx::RectF node_rect(box.x(), box.y(), box.width(), box.height());
  const gfx::RectF intersection = gfx::IntersectRects(node_rect, area_px);
  return {
      .node_area = static_cast<double>(box.width()) * box.height(),
      .overlap =
          (static_cast<double>(intersection.width()) * intersection.height()) /
          target_area,
  };
}

AreaNodeMatch FindCoveringNodeInDocument(
    const ContentNode& doc_root,
    const std::string& doc_id,
    const AnnotatedPageContent& page_content,
    const gfx::RectF& area_px,
    double target_area) {
  const ContentAttributes& root_attrs =
      page_content.root_node().content_attributes();
  AreaNodeMatch best_in_doc;
  std::vector<const ContentNode*> stack = {&doc_root};
  while (!stack.empty()) {
    const ContentNode* node = stack.back();
    stack.pop_back();
    const ContentAttributes& attributes = node->content_attributes();
    const auto& box = attributes.geometry().visible_bounding_box();
    if (!IsBackground(attributes, root_attrs) && box.width() > 0 &&
        box.height() > 0) {
      const AreaOverlap overlap =
          ComputeNodeAreaOverlap(attributes, area_px, target_area);
      if (overlap.node_area > 0.0 &&
          overlap.overlap >= kMinAreaEnclosureFraction) {
        const int node_z =
            attributes.interaction_info().has_document_scoped_z_order()
                ? attributes.interaction_info().document_scoped_z_order()
                : std::numeric_limits<int>::min();
        if (!best_in_doc.node || node_z > best_in_doc.z_order ||
            (node_z == best_in_doc.z_order &&
             overlap.node_area <= best_in_doc.area)) {
          best_in_doc.node = node;
          best_in_doc.document_id = doc_id;
          best_in_doc.z_order = node_z;
          best_in_doc.area = overlap.node_area;
        }
      }
    }
    // Document-scoped z-orders only compare within their own document; inspect
    // an iframe's document only if that iframe node wins in this document.
    if (attributes.attribute_type() ==
        optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
      continue;
    }
    for (const ContentNode& child : base::Reversed(node->children_nodes())) {
      stack.push_back(&child);
    }
  }
  if (!best_in_doc.node) {
    return {};
  }
  if (best_in_doc.node->content_attributes().attribute_type() ==
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
    if (IsCrossOriginFrame(*best_in_doc.node, page_content)) {
      return {};
    }
    const auto& frame_data =
        best_in_doc.node->content_attributes().iframe_data().frame_data();
    if (!frame_data.has_document_identifier() ||
        frame_data.document_identifier().serialized_token().empty() ||
        best_in_doc.node->children_nodes_size() != 1) {
      return {};
    }
    return FindCoveringNodeInDocument(
        best_in_doc.node->children_nodes(0),
        frame_data.document_identifier().serialized_token(), page_content,
        area_px, target_area);
  }
  const ContentNode* resolved = FindControlOrSelf(
      doc_root, *best_in_doc.node, /*point=*/std::nullopt, page_content);
  if (!resolved || IsBackground(resolved->content_attributes(), root_attrs)) {
    return {};
  }
  best_in_doc.node = resolved;
  return best_in_doc;
}

}  // namespace

std::optional<base::DictValue> DescribeNodeAtPoint(
    const optimization_guide::proto::AnnotatedPageContent& page_content,
    const gfx::PointF& point,
    float scale_factor) {
  if (scale_factor <= 0) {
    return std::nullopt;
  }
  // The page content's geometry is in device pixels relative to the viewport.
  const gfx::Point device_point =
      gfx::ToFlooredPoint(gfx::ScalePoint(point, scale_factor));
  std::optional<optimization_guide::TargetNodeInfo> target =
      optimization_guide::FindNodeAtPoint(page_content, device_point);
  if (!target) {
    return std::nullopt;
  }
  const ContentNode* found = FindControlOrSelf(
      page_content.root_node(), *target->node, device_point, page_content);
  // The hit test looks in an open popup, e.g. a <select>'s, first. A popup
  // that the page's main document opened is the page's own content; one
  // opened from a frame might be of another origin, so is left alone.
  if (!found && page_content.has_popup_window() &&
      page_content.popup_window().opener_document_id().serialized_token() ==
          page_content.main_frame_data()
              .document_identifier()
              .serialized_token()) {
    found = FindControlOrSelf(page_content.popup_window().root_node(),
                              *target->node, device_point, page_content);
  }
  if (!found) {
    return std::nullopt;
  }
  const ContentNode& node = *found;
  const ContentAttributes& attributes = node.content_attributes();
  if (IsBackground(attributes, page_content.root_node().content_attributes())) {
    return std::nullopt;
  }

  base::DictValue description;
  if (attributes.has_common_ancestor_dom_node_id()) {
    description.Set("dom_node_id", attributes.common_ancestor_dom_node_id());
  }
  description.Set("document_id",
                  target->document_identifier.serialized_token());
  description.Merge(DescribeNode(node, page_content, scale_factor));
  return description;
}

std::optional<base::DictValue> DescribeNodeForArea(
    const optimization_guide::proto::AnnotatedPageContent& page_content,
    const gfx::RectF& area_bounds_dip,
    float scale_factor) {
  if (!std::isfinite(scale_factor) || scale_factor <= 0 ||
      area_bounds_dip.IsEmpty() || !std::isfinite(area_bounds_dip.x()) ||
      !std::isfinite(area_bounds_dip.y()) ||
      !std::isfinite(area_bounds_dip.width()) ||
      !std::isfinite(area_bounds_dip.height())) {
    return std::nullopt;
  }
  const gfx::RectF area_px = gfx::ScaleRect(area_bounds_dip, scale_factor);
  const double target_area =
      static_cast<double>(area_px.width()) * area_px.height();
  if (!(target_area > 0.0)) {
    return std::nullopt;
  }

  const std::string& main_doc_id =
      page_content.main_frame_data().document_identifier().serialized_token();
  AreaNodeMatch best;
  if (page_content.has_popup_window()) {
    const auto& popup_box = page_content.popup_window()
                                .root_node()
                                .content_attributes()
                                .geometry()
                                .visible_bounding_box();
    const gfx::RectF popup_rect(popup_box.x(), popup_box.y(), popup_box.width(),
                                popup_box.height());
    const bool opened_by_main =
        !main_doc_id.empty() &&
        page_content.popup_window().has_opener_document_id() &&
        page_content.popup_window().opener_document_id().serialized_token() ==
            main_doc_id;
    if (popup_rect.IsEmpty() || popup_rect.Intersects(area_px)) {
      if (opened_by_main) {
        best = FindCoveringNodeInDocument(
            page_content.popup_window().root_node(), main_doc_id, page_content,
            area_px, target_area);
      }
      // Do not fall through to the main document when the area overlaps an
      // open popup: obscured content behind the popup should not win, and the
      // caller's centroid hit test can decide.
      if (!best.node && !popup_rect.IsEmpty()) {
        return std::nullopt;
      }
    }
  }
  if (!best.node) {
    best = FindCoveringNodeInDocument(page_content.root_node(), main_doc_id,
                                      page_content, area_px, target_area);
  }
  if (!best.node) {
    return std::nullopt;
  }

  base::DictValue description;
  const ContentAttributes& attributes = best.node->content_attributes();
  if (attributes.has_common_ancestor_dom_node_id()) {
    description.Set("dom_node_id", attributes.common_ancestor_dom_node_id());
  }
  description.Set("document_id", best.document_id);
  description.Merge(DescribeNode(*best.node, page_content, scale_factor));
  return description;
}

base::DictValue DescribeNode(const ContentNode& node,
                             const AnnotatedPageContent& page_content,
                             float scale_factor) {
  CHECK_GT(scale_factor, 0.0f);
  const ContentAttributes& attributes = node.content_attributes();
  base::DictValue description;
  description.Set("type", TypeName(attributes));
  if (!attributes.label().empty()) {
    description.Set("label", attributes.label());
  }
  if (std::string text = CollectText(node, page_content); !text.empty()) {
    description.Set("text", std::move(text));
  }
  const auto& box = attributes.geometry().visible_bounding_box();
  const gfx::Rect bounds = gfx::ScaleToEnclosingRect(
      gfx::Rect(box.x(), box.y(), box.width(), box.height()), 1 / scale_factor);
  description.Set("bounds", base::DictValue()
                                .Set("x", bounds.x())
                                .Set("y", bounds.y())
                                .Set("width", bounds.width())
                                .Set("height", bounds.height()));
  return description;
}

bool IsCrossOriginFrame(const ContentNode& node,
                        const AnnotatedPageContent& page_content) {
  const ContentAttributes& attributes = node.content_attributes();
  if (attributes.attribute_type() !=
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
    return false;
  }
  if (!attributes.iframe_data().has_frame_data()) {
    return true;
  }
  return !IsSameSecurityOrigin(
      attributes.iframe_data().frame_data().security_origin(),
      page_content.main_frame_data().security_origin());
}

bool IsSameSecurityOrigin(const optimization_guide::proto::SecurityOrigin& a,
                          const optimization_guide::proto::SecurityOrigin& b) {
  // The value is a scheme, host and port for an origin that has them and a
  // nonce for an opaque one, so it only means something together with which
  // of the two the origin is.
  return !a.value().empty() && a.opaque() == b.opaque() &&
         a.value() == b.value();
}

}  // namespace actor
