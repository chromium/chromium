// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/inspector/inspector_highlight.h"

#include <memory>
#include <optional>

#include "base/numerics/angle_conversions.h"
#include "third_party/blink/renderer/core/css/css_color.h"
#include "third_party/blink/renderer/core/css/css_computed_style_declaration.h"
#include "third_party/blink/renderer/core/css/css_grid_auto_repeat_value.h"
#include "third_party/blink/renderer/core/css/css_grid_integer_repeat_value.h"
#include "third_party/blink/renderer/core/css/css_numeric_literal_value.h"
#include "third_party/blink/renderer/core/css/css_property_name.h"
#include "third_party/blink/renderer/core/css/css_property_names.h"
#include "third_party/blink/renderer/core/css/css_value.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"
#include "third_party/blink/renderer/core/dom/column_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/geometry/dom_rect.h"
#include "third_party/blink/renderer/core/inspector/dom_traversal_utils.h"
#include "third_party/blink/renderer/core/inspector/inspector_dom_agent.h"
#include "third_party/blink/renderer/core/inspector/node_content_visibility_state.h"
#include "third_party/blink/renderer/core/inspector/protocol/overlay.h"
#include "third_party/blink/renderer/core/intersection_observer/intersection_geometry.h"
#include "third_party/blink/renderer/core/layout/adjust_for_absolute_zoom.h"
#include "third_party/blink/renderer/core/layout/flex/devtools_flex_info.h"
#include "third_party/blink/renderer/core/layout/flex/layout_flexible_box.h"
#include "third_party/blink/renderer/core/layout/grid/layout_grid.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/layout_grid_lanes.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_inline.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/layout/logical_box_fragment.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/layout/shapes/shape_outside_info.h"
#include "third_party/blink/renderer/core/page/chrome_client.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/style/default_anchor_data.h"
#include "third_party/blink/renderer/core/style/position_area.h"
#include "third_party/blink/renderer/core/style/scoped_css_name.h"
#include "third_party/blink/renderer/core/style/style_position_anchor.h"
#include "third_party/blink/renderer/platform/geometry/layout_unit.h"
#include "third_party/blink/renderer/platform/geometry/path.h"
#include "third_party/blink/renderer/platform/geometry/path_builder.h"
#include "third_party/blink/renderer/platform/geometry/physical_offset.h"
#include "third_party/blink/renderer/platform/text/writing_mode.h"
#include "third_party/blink/renderer/platform/web_test_support.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"

namespace blink {

namespace {

inline LayoutBox* ContentLayoutBoxFromNode(Node* node) {
  LayoutObject* layout_object = node->GetLayoutObject();
  if (!layout_object) {
    return nullptr;
  }
  if (auto* block = DynamicTo<LayoutBlock>(layout_object)) {
    auto* content_layout_box = block->ContentLayoutBox();
    DCHECK(content_layout_box)
        << "Node " << node->nodeName() << " has no content layout box.";
    return content_layout_box;
  }
  return nullptr;
}

class HighlightPathBuilder {
  STACK_ALLOCATED();

 public:
  HighlightPathBuilder() : path_(protocol::ListValue::create()) {}
  HighlightPathBuilder(const HighlightPathBuilder&) = delete;
  HighlightPathBuilder& operator=(const HighlightPathBuilder&) = delete;
  virtual ~HighlightPathBuilder() = default;

  std::unique_ptr<protocol::ListValue> Release() { return std::move(path_); }

  void AppendPath(const Path& path, float scale) {
    path.Apply([this, scale](const PathElement& path_element) {
      AppendPathElement(path_element, scale);
    });
  }

 protected:
  virtual gfx::PointF TranslatePoint(const gfx::PointF& point) { return point; }

 private:
  void AppendPathElement(const PathElement&, float scale);
  void AppendPathCommandAndPoints(const char* command,
                                  base::span<const gfx::PointF> points,
                                  float scale);

  std::unique_ptr<protocol::ListValue> path_;
};

void HighlightPathBuilder::AppendPathCommandAndPoints(
    const char* command,
    base::span<const gfx::PointF> points,
    float scale) {
  path_->pushValue(protocol::StringValue::create(command));
  for (const auto& orig_point : points) {
    gfx::PointF point = TranslatePoint(gfx::ScalePoint(orig_point, scale));
    path_->pushValue(protocol::FundamentalValue::create(point.x()));
    path_->pushValue(protocol::FundamentalValue::create(point.y()));
  }
}

void HighlightPathBuilder::AppendPathElement(const PathElement& path_element,
                                             float scale) {
  switch (path_element.type) {
    // The points member will contain 1 value.
    case kPathElementMoveToPoint:
      AppendPathCommandAndPoints("M", path_element.points, scale);
      break;
    // The points member will contain 1 value.
    case kPathElementAddLineToPoint:
      AppendPathCommandAndPoints("L", path_element.points, scale);
      break;
    // The points member will contain 3 values.
    case kPathElementAddCurveToPoint:
      AppendPathCommandAndPoints("C", path_element.points, scale);
      break;
    // The points member will contain 2 values.
    case kPathElementAddQuadCurveToPoint:
      AppendPathCommandAndPoints("Q", path_element.points, scale);
      break;
    // The points member will contain no values.
    case kPathElementCloseSubpath:
      AppendPathCommandAndPoints("Z", path_element.points, scale);
      break;
  }
}

class ShapePathBuilder : public HighlightPathBuilder {
 public:
  ShapePathBuilder(LocalFrameView& view,
                   LayoutObject& layout_object,
                   const ShapeOutsideInfo& shape_outside_info,
                   float scale)
      : view_(&view),
        layout_object_(&layout_object),
        shape_outside_info_(shape_outside_info),
        scale_(scale) {}

  static std::unique_ptr<protocol::ListValue> BuildPath(
      LocalFrameView& view,
      LayoutObject& layout_object,
      const ShapeOutsideInfo& shape_outside_info,
      const Path& path,
      float scale) {
    ShapePathBuilder builder(view, layout_object, shape_outside_info, scale);
    builder.AppendPath(path, 1.f);
    return builder.Release();
  }

 protected:
  gfx::PointF TranslatePoint(const gfx::PointF& point) override {
    PhysicalOffset layout_object_point = PhysicalOffset::FromPointFRound(
        shape_outside_info_.ShapeToLayoutObjectPoint(point));
    // TODO(pfeldman): Is this kIgnoreTransforms correct?
    gfx::PointF viewport_point(view_->FrameToViewport(
        ToRoundedPoint(layout_object_->LocalToAbsolutePoint(
            layout_object_point, {MapCoordinatesMode::kIgnoreTransforms}))));
    viewport_point.Scale(scale_);
    return viewport_point;
  }

 private:
  LocalFrameView* view_;
  LayoutObject* const layout_object_;
  const ShapeOutsideInfo& shape_outside_info_;
  float scale_;
};

std::unique_ptr<protocol::Array<double>> BuildArrayForQuad(
    const gfx::QuadF& quad) {
  return std::make_unique<std::vector<double>, std::initializer_list<double>>(
      {quad.p1().x(), quad.p1().y(), quad.p2().x(), quad.p2().y(),
       quad.p3().x(), quad.p3().y(), quad.p4().x(), quad.p4().y()});
}

Path QuadToPath(const gfx::QuadF& quad) {
  return PathBuilder()
      .MoveTo(quad.p1())
      .LineTo(quad.p2())
      .LineTo(quad.p3())
      .LineTo(quad.p4())
      .Close()
      .Finalize();
}

Path RowQuadToPath(const gfx::QuadF& quad, bool draw_end_line) {
  PathBuilder quad_path;
  quad_path.MoveTo(quad.p1());
  quad_path.LineTo(quad.p2());
  if (draw_end_line) {
    quad_path.MoveTo(quad.p3());
    quad_path.LineTo(quad.p4());
  }
  return quad_path.Finalize();
}

Path ColumnQuadToPath(const gfx::QuadF& quad, bool draw_end_line) {
  PathBuilder quad_path;
  quad_path.MoveTo(quad.p1());
  quad_path.LineTo(quad.p4());
  if (draw_end_line) {
    quad_path.MoveTo(quad.p3());
    quad_path.LineTo(quad.p2());
  }
  return quad_path.Finalize();
}

gfx::PointF FramePointToViewport(const LocalFrameView* view,
                                 gfx::PointF point_in_frame) {
  gfx::PointF point_in_root_frame = view->ConvertToRootFrame(point_in_frame);
  return view->GetPage()->GetVisualViewport().RootFrameToViewport(
      point_in_root_frame);
}

float PageScaleFromFrameView(const LocalFrameView* frame_view) {
  return 1.f / frame_view->GetPage()->GetVisualViewport().Scale();
}

// Scales `quads` by the page scale factor of `view` and writes them to
// `result`.
void BuildArrayForQuads(
    const LocalFrameView* view,
    Vector<gfx::QuadF>& quads,
    std::unique_ptr<protocol::Array<protocol::Array<double>>>* result) {
  float scale = PageScaleFromFrameView(view);
  *result = std::make_unique<protocol::Array<protocol::Array<double>>>();
  for (gfx::QuadF& quad : quads) {
    quad.Scale(scale, scale);
    (*result)->emplace_back(BuildArrayForQuad(quad));
  }
}

float DeviceScaleFromFrameView(const LocalFrameView* frame_view) {
  return 1.f / frame_view->GetChromeClient()->WindowToViewportScalar(
                   &frame_view->GetFrame(), 1.f);
}

void FrameQuadToViewport(const LocalFrameView* view, gfx::QuadF& quad) {
  quad.set_p1(FramePointToViewport(view, quad.p1()));
  quad.set_p2(FramePointToViewport(view, quad.p2()));
  quad.set_p3(FramePointToViewport(view, quad.p3()));
  quad.set_p4(FramePointToViewport(view, quad.p4()));
}

const ShapeOutsideInfo* ShapeOutsideInfoForNode(Node* node,
                                                Shape::DisplayPaths* paths,
                                                gfx::QuadF* bounds) {
  LayoutObject* layout_object = node->GetLayoutObject();
  if (!layout_object || !layout_object->IsBox() ||
      !To<LayoutBox>(layout_object)->GetShapeOutsideInfo())
    return nullptr;

  LocalFrameView* containing_view = node->GetDocument().View();
  auto* layout_box = To<LayoutBox>(layout_object);
  const ShapeOutsideInfo* shape_outside_info =
      layout_box->GetShapeOutsideInfo();

  shape_outside_info->ComputedShape().BuildDisplayPaths(*paths);

  PhysicalRect shape_bounds =
      shape_outside_info->ComputedShapePhysicalBoundingBox();
  *bounds = layout_box->LocalRectToAbsoluteQuad(shape_bounds);
  FrameQuadToViewport(containing_view, *bounds);

  return shape_outside_info;
}

String ToHEXA(const Color& color) {
  return Format("#{:02X}{:02X}{:02X}{:02X}", color.Red(), color.Green(),
                color.Blue(), color.AlphaAsInteger());
}

std::unique_ptr<protocol::ListValue> ToRGBAList(const Color& color) {
  SkColor4f skColor = color.toSkColor4f();

  std::unique_ptr<protocol::ListValue> list = protocol::ListValue::create();
  list->pushValue(protocol::FundamentalValue::create(skColor.fR));
  list->pushValue(protocol::FundamentalValue::create(skColor.fG));
  list->pushValue(protocol::FundamentalValue::create(skColor.fB));
  list->pushValue(protocol::FundamentalValue::create(skColor.fA));
  return list;
}

namespace ContrastAlgorithmEnum = protocol::Overlay::ContrastAlgorithmEnum;

String ContrastAlgorithmToString(const ContrastAlgorithm& contrast_algorithm) {
  // It reuses the protocol string constants to avoid duplicating the string
  // values. These string values are sent to the overlay code that is expected
  // to handle them properly.
  switch (contrast_algorithm) {
    case ContrastAlgorithm::kAa:
      return ContrastAlgorithmEnum::Aa;
    case ContrastAlgorithm::kAaa:
      return ContrastAlgorithmEnum::Aaa;
    case ContrastAlgorithm::kApca:
      return ContrastAlgorithmEnum::Apca;
  }
}
}  // namespace

void AppendStyleInfo(Element* element,
                     protocol::DictionaryValue* element_info,
                     const InspectorHighlightContrastInfo& node_contrast,
                     const ContrastAlgorithm& contrast_algorithm) {
  std::unique_ptr<protocol::DictionaryValue> computed_style =
      protocol::DictionaryValue::create();
  CSSComputedStyleDeclaration* style =
      MakeGarbageCollected<CSSComputedStyleDeclaration>(element, true);
  Vector<CSSPropertyID> properties;

  // For text nodes, we can show color & font properties.
  bool has_text_children = false;
  for (Node* child = element->firstChild(); !has_text_children && child;
       child = child->nextSibling()) {
    has_text_children = child->IsTextNode();
  }
  if (has_text_children) {
    properties.push_back(CSSPropertyID::kColor);
    properties.push_back(CSSPropertyID::kFontFamily);
    properties.push_back(CSSPropertyID::kFontSize);
    properties.push_back(CSSPropertyID::kLineHeight);
  }

  properties.push_back(CSSPropertyID::kPadding);
  properties.push_back(CSSPropertyID::kMargin);
  properties.push_back(CSSPropertyID::kBackgroundColor);

  for (wtf_size_t i = 0; i < properties.size(); ++i) {
    const CSSValue* value = style->GetPropertyCSSValue(properties[i]);
    if (!value)
      continue;
    AtomicString name = CSSPropertyName(properties[i]).ToAtomicString();
    if (value->IsColorValue()) {
      Color color = static_cast<const cssvalue::CSSColor*>(value)->Value();
      computed_style->setArray(StrCat({name, "-unclamped-rgba"}),
                               ToRGBAList(color));
      if (!Color::IsLegacyColorSpace(color.GetColorSpace())) {
        computed_style->setString(StrCat({name, "-css-text"}),
                                  value->CssText());
      }
      computed_style->setString(name, ToHEXA(color));
    } else {
      computed_style->setString(name, value->CssText());
    }
  }
  element_info->setValue("style", std::move(computed_style));

  if (!node_contrast.font_size.empty()) {
    std::unique_ptr<protocol::DictionaryValue> contrast =
        protocol::DictionaryValue::create();
    contrast->setString("fontSize", node_contrast.font_size);
    contrast->setString("fontWeight", node_contrast.font_weight);
    contrast->setString("backgroundColor",
                        ToHEXA(node_contrast.background_color));
    contrast->setArray("backgroundColorUnclampedRgba",
                       ToRGBAList(node_contrast.background_color));
    contrast->setString("backgroundColorCssText",
                        node_contrast.background_color.SerializeAsCSSColor());
    contrast->setString("contrastAlgorithm",
                        ContrastAlgorithmToString(contrast_algorithm));
    contrast->setDouble("textOpacity", node_contrast.text_opacity);
    element_info->setValue("contrast", std::move(contrast));
  }
}

std::unique_ptr<protocol::DictionaryValue> BuildElementInfo(Element* element) {
  std::unique_ptr<protocol::DictionaryValue> element_info =
      protocol::DictionaryValue::create();
  Element* real_element = element;
  auto* pseudo_element = DynamicTo<PseudoElement>(element);
  if (pseudo_element) {
    real_element = &pseudo_element->UltimateOriginatingElement();
  }
  bool is_xhtml = real_element->GetDocument().IsXHTMLDocument();
  element_info->setString(
      "tagName", is_xhtml ? real_element->nodeName()
                          : real_element->nodeName().DeprecatedLower());
  element_info->setString("idValue", real_element->GetIdAttribute());
  StringBuilder class_names;
  if (real_element->HasClass() && real_element->IsStyledElement()) {
    HashSet<AtomicString> used_class_names;
    const SpaceSplitString& class_names_string = real_element->ClassNames();
    wtf_size_t class_name_count = class_names_string.size();
    for (wtf_size_t i = 0; i < class_name_count; ++i) {
      const AtomicString& class_name = class_names_string[i];
      if (!used_class_names.insert(class_name).is_new_entry)
        continue;
      class_names.Append('.');
      class_names.Append(class_name);
    }
  }
  if (pseudo_element) {
    class_names.Append(pseudo_element->nodeName());
    const AtomicString& pseudo_argument = pseudo_element->GetPseudoArgument();
    if (!pseudo_argument.IsNull()) {
      class_names.Append('(');
      class_names.Append(pseudo_argument);
      class_names.Append(')');
    }
  }
  if (!class_names.empty())
    element_info->setString("className", class_names.ReleaseString());

  LayoutObject* layout_object = element->GetLayoutObject();
  LocalFrameView* containing_view = element->GetDocument().View();
  if (!layout_object || !containing_view)
    return element_info;

  // layoutObject the GetBoundingClientRect() data in the tooltip
  // to be consistent with the rulers (see http://crbug.com/262338).

  DCHECK(element->GetDocument().Lifecycle().GetState() >=
         DocumentLifecycle::kLayoutClean);
  gfx::RectF bounding_box = element->GetBoundingClientRectNoLifecycleUpdate();
  element_info->setString("nodeWidth", String::Number(bounding_box.width()));
  element_info->setString("nodeHeight", String::Number(bounding_box.height()));

  element_info->setBoolean("isKeyboardFocusable",
                           element->IsKeyboardFocusableSlow());
  element_info->setString("accessibleName",
                          element->ComputedNameNoLifecycleUpdate());
  element_info->setString("accessibleRole",
                          element->ComputedRoleNoLifecycleUpdate());

  element_info->setString("layoutObjectName", layout_object->GetName());

  return element_info;
}

namespace {
std::unique_ptr<protocol::DictionaryValue> BuildTextNodeInfo(Text* text_node) {
  std::unique_ptr<protocol::DictionaryValue> text_info =
      protocol::DictionaryValue::create();
  LayoutObject* layout_object = text_node->GetLayoutObject();
  if (!layout_object || !layout_object->IsText())
    return text_info;
  PhysicalRect bounding_box =
      To<LayoutText>(layout_object)->VisualOverflowRect();
  text_info->setString("nodeWidth", bounding_box.Width().ToString());
  text_info->setString("nodeHeight", bounding_box.Height().ToString());
  text_info->setString("tagName", "#text");
  text_info->setBoolean("showAccessibilityInfo", false);
  return text_info;
}

void AppendLineStyleConfig(
    const std::optional<LineStyle>& line_style,
    std::unique_ptr<protocol::DictionaryValue>& parent_config,
    String line_name) {
  if (!line_style || line_style->IsFullyTransparent()) {
    return;
  }

  std::unique_ptr<protocol::DictionaryValue> config =
      protocol::DictionaryValue::create();
  config->setString("color", line_style->color.SerializeAsCSSColor());
  config->setString("pattern", line_style->pattern);

  parent_config->setValue(line_name, std::move(config));
}

void AppendBoxStyleConfig(
    const std::optional<BoxStyle>& box_style,
    std::unique_ptr<protocol::DictionaryValue>& parent_config,
    String box_name) {
  if (!box_style || box_style->IsFullyTransparent()) {
    return;
  }

  std::unique_ptr<protocol::DictionaryValue> config =
      protocol::DictionaryValue::create();
  config->setString("fillColor", box_style->fill_color.SerializeAsCSSColor());
  config->setString("hatchColor", box_style->hatch_color.SerializeAsCSSColor());

  parent_config->setValue(box_name, std::move(config));
}

std::unique_ptr<protocol::DictionaryValue>
BuildFlexContainerHighlightConfigInfo(
    const InspectorFlexContainerHighlightConfig& flex_config) {
  std::unique_ptr<protocol::DictionaryValue> flex_config_info =
      protocol::DictionaryValue::create();

  AppendLineStyleConfig(flex_config.container_border, flex_config_info,
                        "containerBorder");
  AppendLineStyleConfig(flex_config.line_separator, flex_config_info,
                        "lineSeparator");
  AppendLineStyleConfig(flex_config.item_separator, flex_config_info,
                        "itemSeparator");

  AppendBoxStyleConfig(flex_config.main_distributed_space, flex_config_info,
                       "mainDistributedSpace");
  AppendBoxStyleConfig(flex_config.cross_distributed_space, flex_config_info,
                       "crossDistributedSpace");
  AppendBoxStyleConfig(flex_config.row_gap_space, flex_config_info,
                       "rowGapSpace");
  AppendBoxStyleConfig(flex_config.column_gap_space, flex_config_info,
                       "columnGapSpace");
  AppendLineStyleConfig(flex_config.cross_alignment, flex_config_info,
                        "crossAlignment");

  return flex_config_info;
}

std::unique_ptr<protocol::DictionaryValue> BuildFlexItemHighlightConfigInfo(
    const InspectorFlexItemHighlightConfig& flex_config) {
  std::unique_ptr<protocol::DictionaryValue> flex_config_info =
      protocol::DictionaryValue::create();

  AppendBoxStyleConfig(flex_config.base_size_box, flex_config_info,
                       "baseSizeBox");
  AppendLineStyleConfig(flex_config.base_size_border, flex_config_info,
                        "baseSizeBorder");
  AppendLineStyleConfig(flex_config.flexibility_arrow, flex_config_info,
                        "flexibilityArrow");

  return flex_config_info;
}

std::unique_ptr<protocol::DictionaryValue> BuildGridHighlightConfigInfo(
    const InspectorGridHighlightConfig& grid_config) {
  std::unique_ptr<protocol::DictionaryValue> grid_config_info =
      protocol::DictionaryValue::create();
  grid_config_info->setBoolean("gridBorderDash", grid_config.grid_border_dash);
  grid_config_info->setBoolean("rowLineDash", grid_config.row_line_dash);
  grid_config_info->setBoolean("columnLineDash", grid_config.column_line_dash);
  grid_config_info->setBoolean("showGridExtensionLines",
                               grid_config.show_grid_extension_lines);
  grid_config_info->setBoolean("showPositiveLineNumbers",
                               grid_config.show_positive_line_numbers);
  grid_config_info->setBoolean("showNegativeLineNumbers",
                               grid_config.show_negative_line_numbers);
  grid_config_info->setBoolean("showAreaNames", grid_config.show_area_names);
  grid_config_info->setBoolean("showLineNames", grid_config.show_line_names);

  if (grid_config.grid_color != Color::kTransparent) {
    grid_config_info->setString("gridBorderColor",
                                grid_config.grid_color.SerializeAsCSSColor());
  }
  if (grid_config.row_line_color != Color::kTransparent) {
    grid_config_info->setString(
        "rowLineColor", grid_config.row_line_color.SerializeAsCSSColor());
  }
  if (grid_config.column_line_color != Color::kTransparent) {
    grid_config_info->setString(
        "columnLineColor", grid_config.column_line_color.SerializeAsCSSColor());
  }
  if (grid_config.row_gap_color != Color::kTransparent) {
    grid_config_info->setString(
        "rowGapColor", grid_config.row_gap_color.SerializeAsCSSColor());
  }
  if (grid_config.column_gap_color != Color::kTransparent) {
    grid_config_info->setString(
        "columnGapColor", grid_config.column_gap_color.SerializeAsCSSColor());
  }
  if (grid_config.row_hatch_color != Color::kTransparent) {
    grid_config_info->setString(
        "rowHatchColor", grid_config.row_hatch_color.SerializeAsCSSColor());
  }
  if (grid_config.column_hatch_color != Color::kTransparent) {
    grid_config_info->setString(
        "columnHatchColor",
        grid_config.column_hatch_color.SerializeAsCSSColor());
  }
  if (grid_config.area_border_color != Color::kTransparent) {
    grid_config_info->setString(
        "areaBorderColor", grid_config.area_border_color.SerializeAsCSSColor());
  }
  if (grid_config.grid_background_color != Color::kTransparent) {
    grid_config_info->setString(
        "gridBackgroundColor",
        grid_config.grid_background_color.SerializeAsCSSColor());
  }
  return grid_config_info;
}

std::unique_ptr<protocol::DictionaryValue>
BuildContainerQueryContainerHighlightConfigInfo(
    const InspectorContainerQueryContainerHighlightConfig& container_config) {
  std::unique_ptr<protocol::DictionaryValue> container_config_info =
      protocol::DictionaryValue::create();

  AppendLineStyleConfig(container_config.container_border,
                        container_config_info, "containerBorder");
  AppendLineStyleConfig(container_config.descendant_border,
                        container_config_info, "descendantBorder");

  return container_config_info;
}

std::unique_ptr<protocol::DictionaryValue>
BuildIsolationModeHighlightConfigInfo(
    const InspectorIsolationModeHighlightConfig& config) {
  std::unique_ptr<protocol::DictionaryValue> config_info =
      protocol::DictionaryValue::create();

  config_info->setString("resizerColor",
                         config.resizer_color.SerializeAsCSSColor());
  config_info->setString("resizerHandleColor",
                         config.resizer_handle_color.SerializeAsCSSColor());
  config_info->setString("maskColor", config.mask_color.SerializeAsCSSColor());

  return config_info;
}

std::unique_ptr<protocol::DictionaryValue> BuildImcbHighlightConfigInfo(
    const InspectorImcbHighlightConfig& config) {
  std::unique_ptr<protocol::DictionaryValue> config_info =
      protocol::DictionaryValue::create();

  AppendLineStyleConfig(config.imcb_border, config_info, "imcbBorder");
  if (!config.imcb_background_color.IsFullyTransparent()) {
    config_info->setString("imcbFillColor",
                           config.imcb_background_color.SerializeAsCSSColor());
  }
  if (!config.insets_background_color.IsFullyTransparent()) {
    config_info->setString(
        "insetsFillColor",
        config.insets_background_color.SerializeAsCSSColor());
  }
  if (!config.insets_hatch_color.IsFullyTransparent()) {
    config_info->setString("insetsHatchColor",
                           config.insets_hatch_color.SerializeAsCSSColor());
  }

  AppendLineStyleConfig(config.anchor_border, config_info, "anchorBorder");
  if (!config.anchor_background_color.IsFullyTransparent()) {
    config_info->setString(
        "anchorFillColor",
        config.anchor_background_color.SerializeAsCSSColor());
  }
  if (config.show_position_area_grid) {
    config_info->setBoolean("showPositionAreaGrid", true);
  }
  AppendLineStyleConfig(config.position_area_grid_line_color, config_info,
                        "positionAreaGridLineColor");
  if (!config.position_area_active_region_color.IsFullyTransparent()) {
    config_info->setString(
        "positionAreaActiveRegionColor",
        config.position_area_active_region_color.SerializeAsCSSColor());
  }

  return config_info;
}

// Swaps |left| and |top| of an offset.
PhysicalOffset Transpose(PhysicalOffset& offset) {
  return PhysicalOffset(offset.top, offset.left);
}

LayoutUnit TranslateRTLCoordinate(const LayoutObject* layout_object,
                                  LayoutUnit position,
                                  const Vector<LayoutUnit>& column_positions) {
  // This should only be called on grid or grid-lanes layout objects.
  DCHECK(layout_object->IsLayoutGridOrGridLanes());
  DCHECK(!layout_object->Style().IsLeftToRightDirection());

  LayoutUnit alignment_offset = column_positions.front();
  LayoutUnit right_grid_edge_position = column_positions.back();
  return right_grid_edge_position + alignment_offset - position;
}

LayoutUnit GetPositionForTrackAt(const LayoutObject* layout_object,
                                 wtf_size_t index,
                                 GridTrackSizingDirection direction,
                                 const Vector<LayoutUnit>& positions) {
  CHECK(index >= 0 && index < positions.size());
  if (direction == kForRows)
    return positions.at(index);

  LayoutUnit position = positions.at(index);
  return layout_object->Style().IsLeftToRightDirection()
             ? position
             : TranslateRTLCoordinate(layout_object, position, positions);
}

LayoutUnit GetPositionForFirstTrack(const LayoutObject* layout_object,
                                    GridTrackSizingDirection direction,
                                    const Vector<LayoutUnit>& positions) {
  return GetPositionForTrackAt(layout_object, 0, direction, positions);
}

LayoutUnit GetPositionForLastTrack(const LayoutObject* layout_object,
                                   GridTrackSizingDirection direction,
                                   const Vector<LayoutUnit>& positions) {
  wtf_size_t index = positions.size() - 1;
  return GetPositionForTrackAt(layout_object, index, direction, positions);
}

PhysicalOffset LocalToAbsolutePoint(Node* node,
                                    PhysicalOffset local,
                                    float scale) {
  LayoutBox* layout_box = ContentLayoutBoxFromNode(node);
  PhysicalOffset abs_point = layout_box->LocalToAbsolutePoint(local);
  gfx::PointF abs_point_in_viewport = FramePointToViewport(
      node->GetDocument().View(), gfx::PointF(abs_point.left, abs_point.top));
  PhysicalOffset scaled_abs_point =
      PhysicalOffset::FromPointFRound(abs_point_in_viewport);
  scaled_abs_point.Scale(scale);
  return scaled_abs_point;
}

String SnapAlignToString(const cc::SnapAlignment& value) {
  switch (value) {
    case cc::SnapAlignment::kNone:
      return "none";
    case cc::SnapAlignment::kStart:
      return "start";
    case cc::SnapAlignment::kEnd:
      return "end";
    case cc::SnapAlignment::kCenter:
      return "center";
  }
}

std::unique_ptr<protocol::ListValue> BuildPathFromQuad(
    const blink::LocalFrameView* containing_view,
    gfx::QuadF quad) {
  FrameQuadToViewport(containing_view, quad);
  HighlightPathBuilder builder;
  builder.AppendPath(QuadToPath(quad),
                     DeviceScaleFromFrameView(containing_view));
  return builder.Release();
}

void BuildSnapAlignment(const cc::ScrollSnapType& snap_type,
                        const cc::SnapAlignment& alignment_block,
                        const cc::SnapAlignment& alignment_inline,
                        std::unique_ptr<protocol::DictionaryValue>& result) {
  const bool is_valid_pair = snap_type.axis == cc::SnapAxis::kPair &&
                             alignment_block != cc::SnapAlignment::kNone &&
                             alignment_inline != cc::SnapAlignment::kNone;
  if (snap_type.axis == cc::SnapAxis::kBlock ||
      snap_type.axis == cc::SnapAxis::kBoth ||
      snap_type.axis == cc::SnapAxis::kY || is_valid_pair) {
    result->setString("alignBlock", SnapAlignToString(alignment_block));
  }
  if (snap_type.axis == cc::SnapAxis::kInline ||
      snap_type.axis == cc::SnapAxis::kBoth ||
      snap_type.axis == cc::SnapAxis::kX || is_valid_pair) {
    result->setString("alignInline", SnapAlignToString(alignment_inline));
  }
}

std::unique_ptr<protocol::DictionaryValue> BuildPosition(
    PhysicalOffset position) {
  std::unique_ptr<protocol::DictionaryValue> result =
      protocol::DictionaryValue::create();
  result->setDouble("x", position.left);
  result->setDouble("y", position.top);
  return result;
}

std::unique_ptr<protocol::ListValue> BuildGridTrackSizes(
    Node* node,
    GridTrackSizingDirection direction,
    float scale,
    LayoutUnit gap,
    std::optional<LayoutUnit> rtl_offset,
    const Vector<LayoutUnit>& positions,
    const Vector<LayoutUnit>& alt_axis_positions,
    const Vector<String>* authored_values,
    std::optional<LayoutUnit> alt_axis_pos = std::nullopt) {
  const LayoutBox* layout_box = ContentLayoutBoxFromNode(node);

  std::unique_ptr<protocol::ListValue> sizes = protocol::ListValue::create();
  wtf_size_t track_count = positions.size();
  if (track_count == 0) {
    return sizes;
  }
  if (!alt_axis_pos) {
    alt_axis_pos = GetPositionForFirstTrack(
        layout_box, OppositeDirection(direction), alt_axis_positions);
  }
  if (rtl_offset && direction == kForRows) {
    *alt_axis_pos += *rtl_offset;
  }

  for (wtf_size_t i = 1; i < track_count; i++) {
    LayoutUnit current_position =
        GetPositionForTrackAt(layout_box, i, direction, positions);
    LayoutUnit prev_position =
        GetPositionForTrackAt(layout_box, i - 1, direction, positions);

    LayoutUnit gap_offset = i < track_count - 1 ? gap : LayoutUnit();
    LayoutUnit width = current_position - prev_position - gap_offset;
    if (rtl_offset && direction == kForColumns) {
      width = prev_position - current_position - gap_offset;
    }
    LayoutUnit main_axis_pos = prev_position + width / 2;
    if (rtl_offset && direction == kForColumns) {
      main_axis_pos = *rtl_offset + prev_position - width / 2;
    }
    auto adjusted_size =
        absolute_zoom::AdjustFloat(width.ToFloat(), layout_box->Style());
    PhysicalOffset track_size_pos(main_axis_pos, *alt_axis_pos);
    if (direction == kForRows)
      track_size_pos = Transpose(track_size_pos);
    std::unique_ptr<protocol::DictionaryValue> size_info =
        BuildPosition(LocalToAbsolutePoint(node, track_size_pos, scale));
    size_info->setDouble("computedSize", adjusted_size);
    if (i - 1 < authored_values->size()) {
      size_info->setString("authoredSize", authored_values->at(i - 1));
    }
    sizes->pushValue(std::move(size_info));
  }

  return sizes;
}

std::unique_ptr<protocol::ListValue> BuildGridPositiveLineNumberPositions(
    Node* node,
    const LayoutUnit& grid_gap,
    GridTrackSizingDirection direction,
    float scale,
    std::optional<LayoutUnit> rtl_offset,
    const Vector<LayoutUnit>& positions,
    const Vector<LayoutUnit>& alt_axis_positions,
    std::optional<LayoutUnit> alt_axis_pos = std::nullopt) {
  const LayoutBox* layout_box = ContentLayoutBoxFromNode(node);

  std::unique_ptr<protocol::ListValue> number_positions =
      protocol::ListValue::create();

  wtf_size_t track_count = positions.size();
  if (track_count == 0) {
    return number_positions;
  }

  if (!alt_axis_pos) {
    alt_axis_pos = GetPositionForFirstTrack(
        layout_box, OppositeDirection(direction), alt_axis_positions);
  }

  if (rtl_offset && direction == kForRows) {
    *alt_axis_pos += *rtl_offset;
  }

  // Find index of the first explicit Grid Line.
  wtf_size_t first_explicit_index =
      layout_box->IsLayoutGrid()
          ? To<LayoutGrid>(layout_box)->ExplicitGridStartForDirection(direction)
          : To<LayoutGridLanes>(layout_box)
                ->ExplicitGridStartForDirection(direction);
  // Go line by line, calculating the offset to fall in the middle of gaps
  // if needed.
  for (wtf_size_t i =
           std::max(first_explicit_index, static_cast<wtf_size_t>(0));
       i < track_count; ++i) {
    LayoutUnit gapOffset = grid_gap / 2;
    if (rtl_offset && direction == kForColumns) {
      gapOffset *= -1;
    }
    // No need for a gap offset if there is no gap, or the first line is
    // explicit, or this is the last line.
    if (grid_gap == 0 || i == 0 || i == track_count - 1) {
      gapOffset = LayoutUnit();
    }
    LayoutUnit offset =
        GetPositionForTrackAt(layout_box, i, direction, positions);
    if (rtl_offset && direction == kForColumns) {
      offset += *rtl_offset;
    }
    PhysicalOffset number_position(offset - gapOffset, *alt_axis_pos);
    if (direction == kForRows)
      number_position = Transpose(number_position);
    number_positions->pushValue(
        BuildPosition(LocalToAbsolutePoint(node, number_position, scale)));
  }

  return number_positions;
}

std::unique_ptr<protocol::ListValue> BuildGridNegativeLineNumberPositions(
    Node* node,
    const LayoutUnit& grid_gap,
    GridTrackSizingDirection direction,
    float scale,
    std::optional<LayoutUnit> rtl_offset,
    const Vector<LayoutUnit>& positions,
    const Vector<LayoutUnit>& alt_axis_positions,
    std::optional<LayoutUnit> alt_axis_pos = std::nullopt) {
  const LayoutBox* layout_box = ContentLayoutBoxFromNode(node);

  std::unique_ptr<protocol::ListValue> number_positions =
      protocol::ListValue::create();

  wtf_size_t track_count = positions.size();
  if (track_count == 0 || alt_axis_positions.size() == 0) {
    return number_positions;
  }

  if (!alt_axis_pos) {
    alt_axis_pos = GetPositionForLastTrack(
        layout_box, OppositeDirection(direction), alt_axis_positions);
  }

  if (rtl_offset && direction == kForRows) {
    *alt_axis_pos += *rtl_offset;
  }

  // This is the number of tracks from the start of the grid, to the end of
  // the explicit grid (including any leading implicit tracks).
  size_t explicit_grid_end_track_count =
      layout_box->IsLayoutGrid()
          ? To<LayoutGrid>(layout_box)->ExplicitGridEndForDirection(direction)
          : To<LayoutGridLanes>(layout_box)
                ->ExplicitGridEndForDirection(direction);

  {
    LayoutUnit first_offset =
        GetPositionForFirstTrack(layout_box, direction, positions);
    if (rtl_offset && direction == kForColumns) {
      first_offset += *rtl_offset;
    }

    // Always start negative numbers at the first line.
    std::unique_ptr<protocol::DictionaryValue> pos =
        protocol::DictionaryValue::create();
    PhysicalOffset number_position(first_offset, *alt_axis_pos);
    if (direction == kForRows)
      number_position = Transpose(number_position);
    number_positions->pushValue(
        BuildPosition(LocalToAbsolutePoint(node, number_position, scale)));
  }

  // Then go line by line, calculating the offset to fall in the middle of gaps
  // if needed.
  for (wtf_size_t i = 1;
       i <= explicit_grid_end_track_count && i < positions.size(); i++) {
    LayoutUnit gapOffset = grid_gap / 2;
    if (rtl_offset && direction == kForColumns) {
      gapOffset *= -1;
    }
    if (grid_gap == 0 ||
        (i == explicit_grid_end_track_count && i == track_count - 1)) {
      gapOffset = LayoutUnit();
    }
    LayoutUnit offset =
        GetPositionForTrackAt(layout_box, i, direction, positions);
    if (rtl_offset && direction == kForColumns) {
      offset += *rtl_offset;
    }
    PhysicalOffset number_position(offset - gapOffset, *alt_axis_pos);
    if (direction == kForRows)
      number_position = Transpose(number_position);
    number_positions->pushValue(
        BuildPosition(LocalToAbsolutePoint(node, number_position, scale)));
  }

  return number_positions;
}

bool IsLayoutNGFlexibleBox(const LayoutObject& layout_object) {
  return layout_object.Style().IsDisplayFlex() && layout_object.IsFlexibleBox();
}

bool IsLayoutNGFlexItem(const LayoutObject& layout_object) {
  return !layout_object.GetNode()->IsDocumentNode() &&
         IsLayoutNGFlexibleBox(*layout_object.Parent()) &&
         To<LayoutBox>(layout_object).IsFlexItem();
}

std::unique_ptr<protocol::DictionaryValue> BuildAreaNamePaths(
    Node* node,
    float scale,
    const Vector<LayoutUnit>& rows,
    const Vector<LayoutUnit>& columns,
    std::optional<LayoutUnit> rtl_offset) {
  const auto* grid = To<LayoutGrid>(ContentLayoutBoxFromNode(node));
  LocalFrameView* containing_view = node->GetDocument().View();
  bool is_rtl = !grid->Style().IsLeftToRightDirection();

  std::unique_ptr<protocol::DictionaryValue> area_paths =
      protocol::DictionaryValue::create();

  if (!grid->Style().GridTemplateAreas()) {
    return area_paths;
  }

  LayoutUnit row_gap = grid->GridGap(kForRows);
  LayoutUnit column_gap = grid->GridGap(kForColumns);

  if (const NamedGridAreaMap* named_area_map =
          grid->CachedPlacementData().line_resolver.NamedAreasMap()) {
    for (const auto& item : *named_area_map) {
      const GridArea& area = item.value;
      const String& name = item.key;

      if (area.columns.StartLine() >= columns.size() ||
          area.columns.EndLine() >= columns.size() ||
          area.rows.StartLine() >= rows.size() ||
          area.rows.EndLine() >= rows.size()) {
        continue;
      }

      auto start_column = GetPositionForTrackAt(grid, area.columns.StartLine(),
                                                kForColumns, columns);
      auto end_column = GetPositionForTrackAt(grid, area.columns.EndLine(),
                                              kForColumns, columns);
      const auto start_row =
          GetPositionForTrackAt(grid, area.rows.StartLine(), kForRows, rows);
      const auto end_row =
          GetPositionForTrackAt(grid, area.rows.EndLine(), kForRows, rows);

      // Only subtract the gap size if the end line isn't the last line in the
      // container.
      const auto row_gap_offset =
          (area.rows.EndLine() == rows.size() - 1) ? LayoutUnit() : row_gap;
      const auto column_gap_offset =
          (area.columns.EndLine() == columns.size() - 1) ? LayoutUnit()
                                                         : column_gap;

      if (is_rtl) {
        const LayoutUnit rtl_offset_val = rtl_offset.value_or(LayoutUnit());
        start_column += rtl_offset_val;
        end_column += rtl_offset_val + column_gap_offset;
      } else {
        end_column -= column_gap_offset;
      }

      gfx::QuadF local_quad(
          gfx::PointF(start_column, start_row),
          gfx::PointF(end_column, start_row),
          gfx::PointF(end_column, end_row - row_gap_offset),
          gfx::PointF(start_column, end_row - row_gap_offset));

      gfx::QuadF area_quad = grid->LocalToAbsoluteQuad(local_quad);
      FrameQuadToViewport(containing_view, area_quad);
      HighlightPathBuilder area_builder;
      area_builder.AppendPath(QuadToPath(area_quad), scale);

      area_paths->setValue(name, area_builder.Release());
    }
  }
  return area_paths;
}

std::unique_ptr<protocol::DictionaryValue> BuildAreaNamePathsForGridLanes(
    Node* node,
    float scale,
    GridTrackSizingDirection direction,
    const Vector<LayoutUnit>& grid_lanes_tracks,
    bool is_for_columns,
    std::optional<LayoutUnit> rtl_offset) {
  const auto* grid_lanes = To<LayoutGridLanes>(node->GetLayoutObject());
  std::unique_ptr<protocol::DictionaryValue> area_paths =
      protocol::DictionaryValue::create();

  if (!grid_lanes->Style().GridTemplateAreas()) {
    return area_paths;
  }

  if (const NamedGridAreaMap* named_area_map =
          grid_lanes->CachedPlacementData().line_resolver.NamedAreasMap()) {
    const LayoutUnit gap =
        grid_lanes->GridGap(is_for_columns ? kForColumns : kForRows);

    // Get container bounds for the cross-axis (non-stacking direction).
    const PhysicalRect content_rect = grid_lanes->PhysicalContentBoxRect();
    const LayoutUnit cross_axis_start =
        is_for_columns ? content_rect.Y() : content_rect.X();
    const LayoutUnit cross_axis_size =
        is_for_columns ? content_rect.Height() : content_rect.Width();
    for (const auto& item : *named_area_map) {
      const GridArea& area = item.value;
      const String& name = item.key;
      const GridSpan grid_lanes_span =
          is_for_columns ? area.columns : area.rows;

      // Validate that the area span fits within our grid-lanes tracks.
      if (grid_lanes_span.StartLine() >= grid_lanes_tracks.size() ||
          grid_lanes_span.EndLine() >= grid_lanes_tracks.size()) {
        continue;
      }

      auto grid_lanes_start_offset = GetPositionForTrackAt(
          grid_lanes, grid_lanes_span.StartLine(),
          is_for_columns ? kForColumns : kForRows, grid_lanes_tracks);
      auto grid_lanes_end_offset = GetPositionForTrackAt(
          grid_lanes, grid_lanes_span.EndLine(),
          is_for_columns ? kForColumns : kForRows, grid_lanes_tracks);
      const LayoutUnit gap_offset =
          (grid_lanes_span.EndLine() == grid_lanes_tracks.size() - 1)
              ? LayoutUnit()
              : gap;

      if (is_for_columns && !grid_lanes->Style().IsLeftToRightDirection()) {
        const LayoutUnit rtl_offset_val = rtl_offset.value_or(LayoutUnit());
        grid_lanes_start_offset += rtl_offset_val;
        grid_lanes_end_offset += rtl_offset_val + gap_offset;
      } else {
        grid_lanes_end_offset -= gap_offset;
      }

      gfx::QuadF local_quad;
      if (is_for_columns) {
        const gfx::PointF p1 =
            gfx::PointF(grid_lanes_start_offset, cross_axis_start);
        const gfx::PointF p2 =
            gfx::PointF(grid_lanes_end_offset, cross_axis_start);
        const gfx::PointF p3 = gfx::PointF(grid_lanes_end_offset,
                                           cross_axis_start + cross_axis_size);
        const gfx::PointF p4 = gfx::PointF(grid_lanes_start_offset,
                                           cross_axis_start + cross_axis_size);
        local_quad = gfx::QuadF(p1, p2, p3, p4);
      } else {
        const gfx::PointF p1 =
            gfx::PointF(cross_axis_start, grid_lanes_start_offset);
        const gfx::PointF p2 = gfx::PointF(cross_axis_start + cross_axis_size,
                                           grid_lanes_start_offset);
        const gfx::PointF p3 = gfx::PointF(cross_axis_start + cross_axis_size,
                                           grid_lanes_end_offset);
        const gfx::PointF p4 =
            gfx::PointF(cross_axis_start, grid_lanes_end_offset);
        local_quad = gfx::QuadF(p1, p2, p3, p4);
      }
      gfx::QuadF area_quad = grid_lanes->LocalToAbsoluteQuad(local_quad);
      FrameQuadToViewport(node->GetDocument().View(), area_quad);
      HighlightPathBuilder area_builder;
      area_builder.AppendPath(QuadToPath(area_quad), scale);
      area_paths->setValue(name, area_builder.Release());
    }
  }

  return area_paths;
}

std::unique_ptr<protocol::ListValue> BuildGridLineNamesInfo(
    Node* node,
    GridTrackSizingDirection direction,
    float scale,
    const Vector<LayoutUnit>& positions,
    const LayoutUnit& alt_axis_pos,
    const LayoutUnit& gap,
    const LayoutObject* layout_object,
    const NamedGridLinesMap& explicit_lines_map,
    const NamedGridLinesMap& implicit_lines_map,
    bool is_rtl) {
  std::unique_ptr<protocol::ListValue> lines = protocol::ListValue::create();

  auto process_grid_lines_map = [&](const NamedGridLinesMap& named_lines_map) {
    for (const auto& item : named_lines_map) {
      const String& name = item.key;

      for (const wtf_size_t index : item.value) {
        if (index >= positions.size()) {
          continue;
        }
        const LayoutUnit track =
            GetPositionForTrackAt(layout_object, index, direction, positions);

        LayoutUnit gap_offset =
            index > 0 && index < positions.size() - 1 ? gap / 2 : LayoutUnit();
        if (is_rtl)
          gap_offset *= -1;

        const LayoutUnit main_axis_pos = track - gap_offset;
        PhysicalOffset line_name_pos(main_axis_pos, alt_axis_pos);

        if (direction == kForRows)
          line_name_pos = Transpose(line_name_pos);

        std::unique_ptr<protocol::DictionaryValue> line =
            BuildPosition(LocalToAbsolutePoint(node, line_name_pos, scale));

        line->setString("name", name);

        lines->pushValue(std::move(line));
      }
    }
  };

  process_grid_lines_map(explicit_lines_map);
  process_grid_lines_map(implicit_lines_map);

  return lines;
}

std::unique_ptr<protocol::ListValue> BuildGridLineNamesForGrid(
    Node* node,
    GridTrackSizingDirection direction,
    float scale,
    const Vector<LayoutUnit>& positions,
    const Vector<LayoutUnit>& alt_axis_positions) {
  auto* grid = To<LayoutGrid>(ContentLayoutBoxFromNode(node));
  const bool is_rtl =
      (direction == kForColumns) && !grid->Style().IsLeftToRightDirection();

  if (alt_axis_positions.size() == 0) {
    return protocol::ListValue::create();
  }

  const LayoutUnit gap = grid->GridGap(direction);
  const LayoutUnit alt_axis_pos = GetPositionForFirstTrack(
      grid, OppositeDirection(direction), alt_axis_positions);

  const NamedGridLinesMap& explicit_lines_map =
      grid->CachedPlacementData().line_resolver.ExplicitNamedLinesMap(
          direction);
  const NamedGridLinesMap& implicit_lines_map =
      grid->CachedPlacementData().line_resolver.ImplicitNamedLinesMap(
          direction);

  return BuildGridLineNamesInfo(node, direction, scale, positions, alt_axis_pos,
                                gap, grid, explicit_lines_map,
                                implicit_lines_map, is_rtl);
}

std::unique_ptr<protocol::ListValue> BuildGridLineNamesForGridLanes(
    Node* node,
    GridTrackSizingDirection direction,
    float scale,
    const Vector<LayoutUnit>& positions,
    LayoutUnit alt_axis_pos) {
  auto* grid_lanes = To<LayoutGridLanes>(ContentLayoutBoxFromNode(node));
  const bool is_rtl = (direction == kForColumns) &&
                      !grid_lanes->Style().IsLeftToRightDirection();
  const LayoutUnit gap = grid_lanes->GridGap(direction);

  const NamedGridLinesMap& explicit_lines_map =
      grid_lanes->CachedPlacementData().line_resolver.ExplicitNamedLinesMap(
          direction);
  const NamedGridLinesMap& implicit_lines_map =
      grid_lanes->CachedPlacementData().line_resolver.ImplicitNamedLinesMap(
          direction);

  return BuildGridLineNamesInfo(node, direction, scale, positions, alt_axis_pos,
                                gap, grid_lanes, explicit_lines_map,
                                implicit_lines_map, is_rtl);
}

// Gets the rotation angle of the grid layout (clock-wise).
int GetRotationAngle(const LayoutObject* layout_object) {
  // Local vector has 135deg bearing to the Y axis.
  int local_vector_bearing = 135;
  gfx::PointF local_a(0, 0);
  gfx::PointF local_b(1, 1);
  gfx::PointF abs_a = layout_object->LocalToAbsolutePoint(local_a);
  gfx::PointF abs_b = layout_object->LocalToAbsolutePoint(local_b);
  // Compute bearing of the absolute vector against the Y axis.
  double theta = atan2(abs_b.x() - abs_a.x(), abs_a.y() - abs_b.y());
  if (theta < 0.0)
    theta += kTwoPiDouble;
  int bearing = std::round(base::RadToDeg(theta));
  return bearing - local_vector_bearing;
}

String GetWritingMode(const ComputedStyle& computed_style) {
  // The grid overlay uses this to flip the grid lines and labels accordingly.
  switch (computed_style.GetWritingMode()) {
    case WritingMode::kVerticalLr:
      return "vertical-lr";
    case WritingMode::kVerticalRl:
      return "vertical-rl";
    case WritingMode::kSidewaysLr:
      return "sideways-lr";
    case WritingMode::kSidewaysRl:
      return "sideways-rl";
    case WritingMode::kHorizontalTb:
      return "horizontal-tb";
  }
}

// Gets the list of authored track size values resolving repeat() functions
// and skipping line names.
Vector<String> GetAuthoredGridTrackSizes(const CSSValue* value,
                                         wtf_size_t auto_repeat_count,
                                         wtf_size_t track_count) {
  Vector<String> result;

  if (!value)
    return result;

  // TODO(alexrudenko): this would not handle track sizes defined using CSS
  // variables.
  const CSSValueList* value_list = DynamicTo<CSSValueList>(value);

  if (!value_list)
    return result;

  result.reserve(track_count);

  for (const auto& list_value : *value_list) {
    if (IsA<cssvalue::CSSGridAutoRepeatValue>(list_value.Get())) {
      Vector<String> repeated_track_sizes;
      for (const auto& auto_repeat_value : To<CSSValueList>(*list_value)) {
        if (!auto_repeat_value->IsGridLineNamesValue())
          repeated_track_sizes.push_back(auto_repeat_value->CssText());
      }
      // There could be only one auto repeat value in a |value_list|, therefore,
      // resetting auto_repeat_count to zero after inserting repeated values.
      for (; auto_repeat_count; --auto_repeat_count)
        result.append_range(repeated_track_sizes);
      continue;
    }

    if (auto* repeated_values =
            DynamicTo<cssvalue::CSSGridIntegerRepeatValue>(list_value.Get())) {
      std::optional<wtf_size_t> repetitions =
          repeated_values->GetRepetitionsIfKnown();
      if (repetitions.has_value()) {
        for (size_t i = 0; i < *repetitions; ++i) {
          for (const auto& repeated_value : *repeated_values) {
            if (repeated_value->IsGridLineNamesValue()) {
              continue;
            }
            result.push_back(repeated_value->CssText());
          }
        }
        continue;
      }
    }

    if (list_value->IsGridLineNamesValue())
      continue;

    result.push_back(list_value->CssText());
  }

  return result;
}

bool IsHorizontalFlex(LayoutObject* layout_flex) {
  return layout_flex->Style().IsHorizontalWritingMode() !=
         layout_flex->Style().ResolvedIsColumnFlexDirection();
}

const DevtoolsFlexInfo* GetFlexLinesAndItems(LayoutBox* layout_box,
                                             bool is_horizontal,
                                             bool is_reverse) {
  if (auto* layout_ng_flex = DynamicTo<LayoutFlexibleBox>(layout_box)) {
    const DevtoolsFlexInfo* flex_info_from_layout =
        layout_ng_flex->FlexLayoutData();
    if (flex_info_from_layout)
      return flex_info_from_layout;
  }

  auto* flex_info = MakeGarbageCollected<DevtoolsFlexInfo>();
  Vector<DevtoolsFlexInfo::Line>& flex_lines = flex_info->lines;
  // Flex containers can't get fragmented yet, but this may change in the
  // future.
  for (const auto& fragment : layout_box->PhysicalFragments()) {
    LayoutUnit progression;

    for (const auto& child : fragment.Children()) {
      const PhysicalFragment* child_fragment = child.get();
      if (!child_fragment || child_fragment->IsOutOfFlowPositioned())
        continue;

      PhysicalSize fragment_size = child_fragment->Size();
      PhysicalOffset fragment_offset = child.Offset();

      const LayoutObject* object = child_fragment->GetLayoutObject();
      const auto* box = To<LayoutBox>(object);
      const PhysicalBoxStrut margins = box->MarginOutsets();

      const LayoutUnit baseline =
          LogicalBoxFragment(layout_box->Style().GetWritingDirection(),
                             *To<PhysicalBoxFragment>(child_fragment))
              .FirstBaselineOrSynthesize(layout_box->Style().GetFontBaseline());
      float adjusted_baseline =
          absolute_zoom::AdjustFloat(baseline + margins.top, box->Style());

      PhysicalRect item_rect =
          PhysicalRect(fragment_offset.left, fragment_offset.top,
                       fragment_size.width, fragment_size.height);
      item_rect.Expand(margins);

      LayoutUnit item_start = is_horizontal ? item_rect.X() : item_rect.Y();
      LayoutUnit item_end = is_horizontal ? item_rect.X() + item_rect.Width()
                                          : item_rect.Y() + item_rect.Height();

      if (flex_lines.empty() ||
          (is_reverse ? item_end > progression : item_start < progression)) {
        flex_lines.emplace_back();
      }

      flex_lines.back().items.push_back(
          DevtoolsFlexInfo::Item(item_rect, LayoutUnit(adjusted_baseline)));

      progression = is_reverse ? item_start : item_end;
    }
  }

  return flex_info;
}

std::unique_ptr<protocol::DictionaryValue> BuildFlexContainerInfo(
    Element* element,
    const InspectorFlexContainerHighlightConfig&
        flex_container_highlight_config,
    float scale) {
  CSSComputedStyleDeclaration* style =
      MakeGarbageCollected<CSSComputedStyleDeclaration>(element, true);
  LocalFrameView* containing_view = element->GetDocument().View();
  auto* layout_box = ContentLayoutBoxFromNode(element);
  bool is_horizontal = IsHorizontalFlex(layout_box);
  bool is_reverse = layout_box->Style().ResolvedIsReverseFlexDirection();

  std::unique_ptr<protocol::DictionaryValue> flex_info =
      protocol::DictionaryValue::create();

  // Create the path for the flex container
  HighlightPathBuilder container_builder;
  PhysicalRect content_box = layout_box->PhysicalContentBoxRect();
  gfx::QuadF content_quad = layout_box->LocalRectToAbsoluteQuad(content_box);
  FrameQuadToViewport(containing_view, content_quad);
  container_builder.AppendPath(QuadToPath(content_quad), scale);

  // Gather all flex items, sorted by flex line.
  const DevtoolsFlexInfo* flex_lines =
      GetFlexLinesAndItems(layout_box, is_horizontal, is_reverse);

  // We send a list of flex lines, each containing a list of flex items, with
  // their baselines, to the frontend.
  std::unique_ptr<protocol::ListValue> lines_info =
      protocol::ListValue::create();
  for (auto line : flex_lines->lines) {
    std::unique_ptr<protocol::ListValue> items_info =
        protocol::ListValue::create();
    for (auto item_data : line.items) {
      std::unique_ptr<protocol::DictionaryValue> item_info =
          protocol::DictionaryValue::create();

      gfx::QuadF item_margin_quad =
          layout_box->LocalRectToAbsoluteQuad(item_data.rect);
      FrameQuadToViewport(containing_view, item_margin_quad);
      HighlightPathBuilder item_builder;
      item_builder.AppendPath(QuadToPath(item_margin_quad), scale);

      item_info->setValue("itemBorder", item_builder.Release());
      item_info->setDouble("baseline", item_data.baseline);

      items_info->pushValue(std::move(item_info));
    }
    lines_info->pushValue(std::move(items_info));
  }

  flex_info->setValue("containerBorder", container_builder.Release());
  flex_info->setArray("lines", std::move(lines_info));
  flex_info->setBoolean("isHorizontalFlow", is_horizontal);
  flex_info->setBoolean("isReverse", is_reverse);
  flex_info->setString(
      "alignItemsStyle",
      style->GetPropertyCSSValue(CSSPropertyID::kAlignItems)->CssText());

  double row_gap_value = 0;
  const CSSValue* row_gap = style->GetPropertyCSSValue(CSSPropertyID::kRowGap);
  if (row_gap->IsNumericLiteralValue()) {
    row_gap_value = To<CSSNumericLiteralValue>(row_gap)->DoubleValue();
  }

  double column_gap_value = 0;
  const CSSValue* column_gap =
      style->GetPropertyCSSValue(CSSPropertyID::kColumnGap);
  if (column_gap->IsNumericLiteralValue()) {
    column_gap_value = To<CSSNumericLiteralValue>(column_gap)->DoubleValue();
  }

  flex_info->setDouble("mainGap",
                       is_horizontal ? column_gap_value : row_gap_value);
  flex_info->setDouble("crossGap",
                       is_horizontal ? row_gap_value : column_gap_value);

  flex_info->setValue(
      "flexContainerHighlightConfig",
      BuildFlexContainerHighlightConfigInfo(flex_container_highlight_config));

  return flex_info;
}

std::unique_ptr<protocol::DictionaryValue> BuildFlexItemInfo(
    Element* element,
    const InspectorFlexItemHighlightConfig& flex_item_highlight_config,
    float scale) {
  std::unique_ptr<protocol::DictionaryValue> flex_info =
      protocol::DictionaryValue::create();

  LayoutObject* layout_object = element->GetLayoutObject();
  bool is_horizontal = IsHorizontalFlex(layout_object->Parent());
  Length base_size = Length::Auto();

  const Length& flex_basis = layout_object->Style().FlexBasis();
  const Length& size = is_horizontal ? layout_object->Style().Width()
                                     : layout_object->Style().Height();

  if (flex_basis.IsFixed()) {
    base_size = flex_basis;
  } else if (flex_basis.IsAuto() && size.IsFixed()) {
    base_size = size;
  }

  // For now, we only care about the cases where we can know the base size.
  if (base_size.IsFixed()) {
    // TODO(crbug.com/592730641): Remove `baseSize`, which ignores transforms,
    // once the overlay frontend only reads `baseSizePath`.
    flex_info->setDouble("baseSize", base_size.Pixels() * scale);
    flex_info->setBoolean("isHorizontalFlow", is_horizontal);
    const bool is_border_box =
        layout_object->Style().BoxSizing() == EBoxSizing::kBorderBox;
    flex_info->setString("boxSizing", is_border_box ? "border" : "content");

    // Map the base size box to the viewport the same way as the item's box
    // model quads (see InspectorHighlightBase::BuildNodeQuads()), so that both
    // go through the same transforms.
    const auto* layout_box = To<LayoutBox>(layout_object);
    PhysicalRect base_size_rect = is_border_box
                                      ? layout_box->PhysicalBorderBoxRect()
                                      : layout_box->PhysicalContentBoxRect();
    if (is_horizontal) {
      base_size_rect.size.width = LayoutUnit(base_size.Pixels());
    } else {
      base_size_rect.size.height = LayoutUnit(base_size.Pixels());
    }
    gfx::QuadF base_size_quad =
        layout_box->LocalRectToAbsoluteQuad(base_size_rect);
    FrameQuadToViewport(element->GetDocument().View(), base_size_quad);
    HighlightPathBuilder base_size_builder;
    base_size_builder.AppendPath(QuadToPath(base_size_quad), scale);
    flex_info->setValue("baseSizePath", base_size_builder.Release());

    flex_info->setValue(
        "flexItemHighlightConfig",
        BuildFlexItemHighlightConfigInfo(flex_item_highlight_config));
  }

  return flex_info;
}

// Builds track paths for grid/grid-lanes layout.
std::unique_ptr<protocol::ListValue> BuildTrackPaths(
    const LayoutObject* layout_object,
    LocalFrameView* containing_view,
    const Vector<LayoutUnit>& track_positions,
    LayoutUnit span_start,
    LayoutUnit span_size,
    LayoutUnit gap,
    GridTrackSizingDirection direction,
    float scale,
    std::optional<LayoutUnit> rtl_offset) {
  HighlightPathBuilder track_builder;
  const bool is_for_columns = direction == kForColumns;

  for (wtf_size_t i = 1; i < track_positions.size(); ++i) {
    LayoutUnit track_start =
        GetPositionForTrackAt(layout_object, i - 1, direction, track_positions);
    LayoutUnit track_size = track_positions.at(i) - track_positions.at(i - 1);

    // Adjusts for final gap.
    if (i != track_positions.size() - 1) {
      track_size -= gap;
    }

    // Handles RTL for columns.
    if (rtl_offset && is_for_columns) {
      track_start += *rtl_offset - track_size;
    }

    PhysicalOffset position = is_for_columns
                                  ? PhysicalOffset(track_start, span_start)
                                  : PhysicalOffset(span_start, track_start);
    PhysicalSize size = is_for_columns ? PhysicalSize(track_size, span_size)
                                       : PhysicalSize(span_size, track_size);
    PhysicalRect track_rect(position, size);
    gfx::QuadF track_quad = layout_object->LocalRectToAbsoluteQuad(track_rect);
    FrameQuadToViewport(containing_view, track_quad);

    const bool draw_end_line = (rtl_offset && is_for_columns)
                                   ? i == 1
                                   : i == track_positions.size() - 1;
    track_builder.AppendPath(
        is_for_columns ? ColumnQuadToPath(track_quad, draw_end_line || gap > 0)
                       : RowQuadToPath(track_quad, draw_end_line || gap > 0),
        scale);
  }

  return track_builder.Release();
}

// Builds gap paths for grid/grid-lanes layout.
std::unique_ptr<protocol::ListValue> BuildGapPaths(
    const LayoutObject* layout_object,
    LocalFrameView* containing_view,
    const Vector<LayoutUnit>& track_positions,
    LayoutUnit span_start,
    LayoutUnit span_size,
    LayoutUnit gap,
    GridTrackSizingDirection direction,
    float scale,
    std::optional<LayoutUnit> rtl_offset) {
  HighlightPathBuilder gap_builder;
  const bool is_for_columns = direction == kForColumns;

  for (wtf_size_t i = 1; i < track_positions.size() - 1; ++i) {
    LayoutUnit gap_start;

    if (!is_for_columns) {
      gap_start = track_positions.at(i) - gap;
    } else {
      gap_start =
          GetPositionForTrackAt(layout_object, i, direction, track_positions);
      if (rtl_offset) {
        gap_start += *rtl_offset;
      } else {
        gap_start -= gap;
      }
    }

    PhysicalOffset gap_position = is_for_columns
                                      ? PhysicalOffset(gap_start, span_start)
                                      : PhysicalOffset(span_start, gap_start);
    PhysicalSize gap_size = is_for_columns ? PhysicalSize(gap, span_size)
                                           : PhysicalSize(span_size, gap);

    PhysicalRect gap_rect(gap_position, gap_size);
    gfx::QuadF gap_quad = layout_object->LocalRectToAbsoluteQuad(gap_rect);
    FrameQuadToViewport(containing_view, gap_quad);
    gap_builder.AppendPath(QuadToPath(gap_quad), scale);
  }

  return gap_builder.Release();
}

std::unique_ptr<protocol::DictionaryValue> BuildGridInfoForGridLanes(
    Element* element,
    const InspectorGridHighlightConfig& grid_highlight_config,
    float scale) {
  LocalFrameView* containing_view = element->GetDocument().View();
  const auto* grid_lanes =
      To<LayoutGridLanes>(ContentLayoutBoxFromNode(element));
  const auto& style = grid_lanes->Style();
  std::unique_ptr<protocol::DictionaryValue> grid_info =
      protocol::DictionaryValue::create();

  grid_info->setInteger("rotationAngle", GetRotationAngle(grid_lanes));
  grid_info->setString("writingMode", GetWritingMode(style));
  const bool is_for_columns =
      style.GridLanesTrackSizingDirection() == kForColumns;

  const Vector<LayoutUnit> grid_lanes_tracks =
      grid_lanes->GridTrackPositions(is_for_columns ? kForColumns : kForRows);
  const LayoutUnit gap =
      grid_lanes->GridGap(is_for_columns ? kForColumns : kForRows) +
      grid_lanes->GridLanesItemOffset(is_for_columns ? kForColumns : kForRows);
  const PhysicalRect content_rect = grid_lanes->PhysicalContentBoxRect();
  const LayoutUnit span_start =
      is_for_columns ? content_rect.Y() : content_rect.X();
  const LayoutUnit span_size =
      is_for_columns ? content_rect.Height() : content_rect.Width();
  const LayoutUnit border_padding_inline_end =
      (grid_lanes->BorderOutsets() + grid_lanes->PaddingOutsets())
          .ConvertToLogical(style.GetWritingDirection())
          .inline_end;
  const LayoutUnit rtl_offset = is_for_columns ? grid_lanes->LogicalWidth() -
                                                     grid_lanes_tracks.back() -
                                                     border_padding_inline_end
                                               : LayoutUnit();
  const bool is_rtl = !style.IsLeftToRightDirection();
  const std::optional<LayoutUnit> optional_rtl_offset =
      is_rtl ? std::optional<LayoutUnit>(rtl_offset) : std::nullopt;

  // Sets empty value for columns/columnGaps and rows/rowGaps - frontend
  // expects both dimensions to be present in the `grid_info`.
  grid_info->setValue(
      "columns", is_for_columns ? BuildTrackPaths(grid_lanes, containing_view,
                                                  grid_lanes_tracks, span_start,
                                                  span_size, gap, kForColumns,
                                                  scale, optional_rtl_offset)
                                : protocol::ListValue::create());
  grid_info->setValue(
      "columnGaps",
      is_for_columns
          ? BuildGapPaths(grid_lanes, containing_view, grid_lanes_tracks,
                          span_start, span_size, gap, kForColumns, scale,
                          optional_rtl_offset)
          : protocol::ListValue::create());
  grid_info->setValue(
      "rows", is_for_columns
                  ? protocol::ListValue::create()
                  : BuildTrackPaths(grid_lanes, containing_view,
                                    grid_lanes_tracks, span_start, span_size,
                                    gap, kForRows, scale, optional_rtl_offset));
  grid_info->setValue(
      "rowGaps", is_for_columns ? protocol::ListValue::create()
                                : BuildGapPaths(grid_lanes, containing_view,
                                                grid_lanes_tracks, span_start,
                                                span_size, gap, kForRows, scale,
                                                optional_rtl_offset));

  // Track sizes.
  if (grid_highlight_config.show_track_sizes) {
    StyleResolver& style_resolver = element->GetDocument().GetStyleResolver();

    HeapHashMap<CSSPropertyName, Member<const CSSValue>> cascaded_values =
        style_resolver.CascadedValuesForElement(element, kPseudoIdNone);

    auto FindCSSValue =
        [&cascaded_values](CSSPropertyID id) -> const CSSValue* {
      auto it = cascaded_values.find(CSSPropertyName(id));
      return it != cascaded_values.end() ? it->value : nullptr;
    };
    Vector<String> grid_lanes_tracks_authored_values =
        GetAuthoredGridTrackSizes(
            FindCSSValue(is_for_columns ? CSSPropertyID::kGridTemplateColumns
                                        : CSSPropertyID::kGridTemplateRows),
            grid_lanes->AutoRepeatCountForDirection(is_for_columns ? kForColumns
                                                                   : kForRows),
            grid_lanes_tracks.size());
    grid_info->setValue(
        is_for_columns ? "columnTrackSizes" : "rowTrackSizes",
        BuildGridTrackSizes(element, is_for_columns ? kForColumns : kForRows,
                            scale, gap, optional_rtl_offset, grid_lanes_tracks,
                            grid_lanes_tracks,
                            &grid_lanes_tracks_authored_values, span_start));
  }

  // Positive column/row line positions.
  if (grid_highlight_config.show_positive_line_numbers) {
    grid_info->setValue(
        is_for_columns ? "positiveColumnLineNumberPositions"
                       : "positiveRowLineNumberPositions",
        BuildGridPositiveLineNumberPositions(
            element, gap, is_for_columns ? kForColumns : kForRows, scale,
            optional_rtl_offset, grid_lanes_tracks, grid_lanes_tracks,
            span_start));
  }

  // Negative column/row line positions.
  if (grid_highlight_config.show_negative_line_numbers) {
    const LayoutUnit span_end =
        is_for_columns ? content_rect.Bottom() : content_rect.Right();
    grid_info->setValue(
        is_for_columns ? "negativeColumnLineNumberPositions"
                       : "negativeRowLineNumberPositions",
        BuildGridNegativeLineNumberPositions(
            element, gap, is_for_columns ? kForColumns : kForRows, scale,
            optional_rtl_offset, grid_lanes_tracks, grid_lanes_tracks,
            span_end));
  }

  // Area names.
  if (grid_highlight_config.show_area_names) {
    grid_info->setValue(
        "areaNames",
        BuildAreaNamePathsForGridLanes(
            element, scale, is_for_columns ? kForColumns : kForRows,
            grid_lanes_tracks, is_for_columns, optional_rtl_offset));
  }

  // Line names.
  if (grid_highlight_config.show_line_names) {
    grid_info->setValue(
        is_for_columns ? "columnLineNameOffsets" : "rowLineNameOffsets",
        BuildGridLineNamesForGridLanes(element,
                                       is_for_columns ? kForColumns : kForRows,
                                       scale, grid_lanes_tracks, span_start));
  }

  // Grid Lanes layout only has one direction, so it doesn't have a grid border
  // constructed by two directions data like grid layout. We'll use the
  // container bounds and grid-lanes tracks to construct the border quad.
  HighlightPathBuilder grid_lanes_border_builder;
  LayoutUnit grid_lanes_container_size =
      GetPositionForLastTrack(grid_lanes,
                              is_for_columns ? kForColumns : kForRows,
                              grid_lanes_tracks) -
      GetPositionForFirstTrack(grid_lanes,
                               is_for_columns ? kForColumns : kForRows,
                               grid_lanes_tracks);
  // In RTL layouts, the track size calculation results in a negative value
  // (e.g., -150 instead of 150) due to coordinate system differences.
  // We need to flip the sign to get the correct positive size for rendering.
  if (is_rtl) {
    grid_lanes_container_size = -grid_lanes_container_size;
  }

  PhysicalSize grid_lanes_size(
      is_for_columns ? grid_lanes_container_size : content_rect.Width(),
      is_for_columns ? content_rect.Height() : grid_lanes_container_size);
  PhysicalRect grid_lanes_rect(
      PhysicalOffset(is_rtl ? content_rect.X() + rtl_offset : content_rect.X(),
                     content_rect.Y()),
      grid_lanes_size);
  gfx::QuadF grid_lanes_quad =
      grid_lanes->LocalRectToAbsoluteQuad(grid_lanes_rect);
  FrameQuadToViewport(containing_view, grid_lanes_quad);
  grid_lanes_border_builder.AppendPath(QuadToPath(grid_lanes_quad), scale);
  grid_info->setValue("gridBorder", grid_lanes_border_builder.Release());
  grid_info->setValue("gridHighlightConfig",
                      BuildGridHighlightConfigInfo(grid_highlight_config));

  return grid_info;
}

std::unique_ptr<protocol::DictionaryValue> BuildGridInfoForGrid(
    Element* element,
    const InspectorGridHighlightConfig& grid_highlight_config,
    float scale,
    bool isPrimary) {
  LocalFrameView* containing_view = element->GetDocument().View();
  std::unique_ptr<protocol::DictionaryValue> grid_info =
      protocol::DictionaryValue::create();
  const auto* grid = To<LayoutGrid>(ContentLayoutBoxFromNode(element));
  const auto& style = grid->Style();
  const Vector<LayoutUnit> rows = grid->GridTrackPositions(kForRows);
  const Vector<LayoutUnit> columns = grid->GridTrackPositions(kForColumns);

  grid_info->setInteger("rotationAngle", GetRotationAngle(grid));

  // The grid track information collected in this method and sent to the overlay
  // frontend assumes that the grid layout is in a horizontal-tb writing-mode.
  // It is the responsibility of the frontend to flip the rendering of the grid
  // overlay based on the following writingMode value.
  grid_info->setString("writingMode", GetWritingMode(style));

  auto row_gap = grid->GridGap(kForRows) + grid->GridItemOffset(kForRows);
  auto column_gap =
      grid->GridGap(kForColumns) + grid->GridItemOffset(kForColumns);
  const bool is_rtl = !style.IsLeftToRightDirection();

  // The last column in RTL will not go to the extent of the grid if not
  // necessary, and will stop sooner if the tracks don't take up the full size
  // of the grid.
  const LayoutUnit border_padding_inline_end =
      (grid->BorderOutsets() + grid->PaddingOutsets())
          .ConvertToLogical(style.GetWritingDirection())
          .inline_end;
  const LayoutUnit rtl_offset =
      grid->LogicalWidth() - columns.back() - border_padding_inline_end;
  const std::optional<LayoutUnit> optional_rtl_offset =
      is_rtl ? std::optional<LayoutUnit>(rtl_offset) : std::nullopt;

  if (grid_highlight_config.show_track_sizes) {
    StyleResolver& style_resolver = element->GetDocument().GetStyleResolver();

    HeapHashMap<CSSPropertyName, Member<const CSSValue>> cascaded_values =
        style_resolver.CascadedValuesForElement(element, kPseudoIdNone);

    auto FindCSSValue =
        [&cascaded_values](CSSPropertyID id) -> const CSSValue* {
      auto it = cascaded_values.find(CSSPropertyName(id));
      return it != cascaded_values.end() ? it->value : nullptr;
    };
    Vector<String> column_authored_values = GetAuthoredGridTrackSizes(
        FindCSSValue(CSSPropertyID::kGridTemplateColumns),
        grid->AutoRepeatCountForDirection(kForColumns), columns.size());
    Vector<String> row_authored_values = GetAuthoredGridTrackSizes(
        FindCSSValue(CSSPropertyID::kGridTemplateRows),
        grid->AutoRepeatCountForDirection(kForRows), rows.size());

    grid_info->setValue(
        "columnTrackSizes",
        BuildGridTrackSizes(element, kForColumns, scale, column_gap,
                            optional_rtl_offset, columns, rows,
                            &column_authored_values));
    grid_info->setValue("rowTrackSizes",
                        BuildGridTrackSizes(element, kForRows, scale, row_gap,
                                            optional_rtl_offset, rows, columns,
                                            &row_authored_values));
  }

  // Rows
  LayoutUnit row_left = columns.front();
  if (is_rtl) {
    row_left += rtl_offset;
  }
  LayoutUnit row_width = columns.back() - columns.front();
  grid_info->setValue(
      "rows", BuildTrackPaths(grid, containing_view, rows, row_left, row_width,
                              row_gap, kForRows, scale, optional_rtl_offset));
  grid_info->setValue(
      "rowGaps", BuildGapPaths(grid, containing_view, rows, row_left, row_width,
                               row_gap, kForRows, scale, optional_rtl_offset));

  // Columns
  LayoutUnit column_top = rows.front();
  LayoutUnit column_height = rows.back() - rows.front();

  if (style.GetWritingMode() == WritingMode::kVerticalLr) {
    grid_info->setValue(
        "writingModeRoot",
        BuildPosition(LocalToAbsolutePoint(
            element, grid->PhysicalContentBoxRect().offset, scale)));
  }
  grid_info->setValue(
      "columns",
      BuildTrackPaths(grid, containing_view, columns, column_top, column_height,
                      column_gap, kForColumns, scale, optional_rtl_offset));
  grid_info->setValue(
      "columnGaps",
      BuildGapPaths(grid, containing_view, columns, column_top, column_height,
                    column_gap, kForColumns, scale, optional_rtl_offset));

  // Positive Row and column Line positions
  if (grid_highlight_config.show_positive_line_numbers) {
    grid_info->setValue("positiveRowLineNumberPositions",
                        BuildGridPositiveLineNumberPositions(
                            element, row_gap, kForRows, scale,
                            optional_rtl_offset, rows, columns));
    grid_info->setValue("positiveColumnLineNumberPositions",
                        BuildGridPositiveLineNumberPositions(
                            element, column_gap, kForColumns, scale,
                            optional_rtl_offset, columns, rows));
  }

  // Negative Row and column Line positions
  if (grid_highlight_config.show_negative_line_numbers) {
    grid_info->setValue("negativeRowLineNumberPositions",
                        BuildGridNegativeLineNumberPositions(
                            element, row_gap, kForRows, scale,
                            optional_rtl_offset, rows, columns));
    grid_info->setValue("negativeColumnLineNumberPositions",
                        BuildGridNegativeLineNumberPositions(
                            element, column_gap, kForColumns, scale,
                            optional_rtl_offset, columns, rows));
  }

  // Area names
  if (grid_highlight_config.show_area_names) {
    grid_info->setValue(
        "areaNames",
        BuildAreaNamePaths(element, scale, rows, columns, optional_rtl_offset));
  }

  // line names
  if (grid_highlight_config.show_line_names) {
    grid_info->setValue(
        "rowLineNameOffsets",
        BuildGridLineNamesForGrid(element, kForRows, scale, rows, columns));
    grid_info->setValue(
        "columnLineNameOffsets",
        BuildGridLineNamesForGrid(element, kForColumns, scale, columns, rows));
  }

  // Grid border
  HighlightPathBuilder grid_border_builder;
  PhysicalOffset grid_position(row_left, column_top);
  PhysicalSize grid_size(row_width, column_height);
  PhysicalRect grid_rect(grid_position, grid_size);
  gfx::QuadF grid_quad = grid->LocalRectToAbsoluteQuad(grid_rect);
  FrameQuadToViewport(containing_view, grid_quad);
  grid_border_builder.AppendPath(QuadToPath(grid_quad), scale);
  grid_info->setValue("gridBorder", grid_border_builder.Release());
  grid_info->setValue("gridHighlightConfig",
                      BuildGridHighlightConfigInfo(grid_highlight_config));

  grid_info->setBoolean("isPrimaryGrid", isPrimary);
  return grid_info;
}

std::unique_ptr<protocol::DictionaryValue> BuildGridInfo(
    Element* element,
    const InspectorGridHighlightConfig& grid_highlight_config,
    float scale,
    bool isPrimary) {
  auto* layout_object = ContentLayoutBoxFromNode(element);

  if (layout_object->IsLayoutGridLanes()) {
    return BuildGridInfoForGridLanes(element, grid_highlight_config, scale);
  }

  return BuildGridInfoForGrid(element, grid_highlight_config, scale, isPrimary);
}

std::unique_ptr<protocol::DictionaryValue> BuildGridInfo(
    Element* element,
    const InspectorHighlightConfig& highlight_config,
    float scale,
    bool isPrimary) {
  // Legacy support for highlight_config.css_grid
  if (highlight_config.css_grid != Color::kTransparent) {
    std::unique_ptr<InspectorGridHighlightConfig> grid_config =
        std::make_unique<InspectorGridHighlightConfig>();
    grid_config->row_line_color = highlight_config.css_grid;
    grid_config->column_line_color = highlight_config.css_grid;
    grid_config->row_line_dash = true;
    grid_config->column_line_dash = true;
    return BuildGridInfo(element, *grid_config, scale, isPrimary);
  }

  return BuildGridInfo(element, *(highlight_config.grid_highlight_config),
                       scale, isPrimary);
}

// Clips the quads from `begin` on to `clip_rect` and removes the ones that end
// up empty. A quad that is only partly inside `clip_rect` is replaced with its
// bounding box clipped to `clip_rect`, which is exact for axis-aligned quads.
void ClipQuads(const gfx::RectF& clip_rect,
               wtf_size_t begin,
               Vector<gfx::QuadF>& quads) {
  wtf_size_t end = begin;
  for (wtf_size_t i = begin; i < quads.size(); ++i) {
    gfx::RectF bounds = quads[i].BoundingBox();
    // An empty rect passes Contains() when it lies inside or on the edge of
    // `clip_rect`, even for an empty `clip_rect`, so drop empty quads first.
    if (bounds.IsEmpty()) {
      continue;
    }
    if (clip_rect.Contains(bounds)) {
      quads[end++] = quads[i];
      continue;
    }
    bounds.Intersect(clip_rect);
    if (!bounds.IsEmpty()) {
      quads[end++] = gfx::QuadF(bounds);
    }
  }
  quads.Shrink(end);
}

// If `clip_rect` is not null, the quads are clipped to it. It is in absolute
// coordinates of the document of `node`, like the quads from AbsoluteQuads().
void CollectQuads(Node* node,
                  bool adjust_for_absolute_zoom,
                  Vector<gfx::QuadF>& out_quads,
                  const gfx::RectF* clip_rect = nullptr) {
  LayoutObject* layout_object = node->GetLayoutObject();
  // For inline elements, absoluteQuads will return a line box based on the
  // line-height and font metrics, which is technically incorrect as replaced
  // elements like images should use their intristic height and expand the
  // linebox  as needed. To get an appropriate quads we descend
  // into the children and have them add their boxes.
  //
  // Elements with display:contents style (such as slots) do not have layout
  // objects and we always look at their contents.
  if (((layout_object && layout_object->IsLayoutInline()) ||
       (!layout_object && node->IsElementNode() &&
        To<Element>(node)->HasDisplayContentsStyle())) &&
      LayoutTreeBuilderTraversal::FirstChild(*node)) {
    for (Node* child = LayoutTreeBuilderTraversal::FirstChild(*node); child;
         child = LayoutTreeBuilderTraversal::NextSibling(*child))
      CollectQuads(child, adjust_for_absolute_zoom, out_quads, clip_rect);
  } else if (layout_object) {
    wtf_size_t old_size = out_quads.size();
    layout_object->AbsoluteQuads(out_quads);
    if (clip_rect) {
      ClipQuads(*clip_rect, old_size, out_quads);
    }
    wtf_size_t new_size = out_quads.size();
    LocalFrameView* containing_view = layout_object->GetFrameView();
    for (wtf_size_t i = old_size; i < new_size; i++) {
      if (containing_view)
        FrameQuadToViewport(containing_view, out_quads[i]);
      if (adjust_for_absolute_zoom) {
        absolute_zoom::AdjustQuadMaybeExcludingCssZoom(out_quads[i],
                                                       *layout_object);
      }
    }
  }
}

std::unique_ptr<protocol::Array<double>> RectForPhysicalRect(
    const PhysicalRect& rect) {
  return std::make_unique<std::vector<double>, std::initializer_list<double>>(
      {rect.X(), rect.Y(), rect.Width(), rect.Height()});
}

// Returns |layout_object|'s bounding box in document coordinates.
PhysicalRect RectInRootFrame(const LayoutObject* layout_object) {
  LocalFrameView* local_frame_view = layout_object->GetFrameView();
  PhysicalRect rect_in_absolute =
      PhysicalRect::EnclosingRect(layout_object->AbsoluteBoundingBoxRectF());
  return local_frame_view
             ? local_frame_view->ConvertToRootFrame(rect_in_absolute)
             : rect_in_absolute;
}

PhysicalRect TextFragmentRectInRootFrame(
    const LayoutObject* layout_object,
    const LayoutText::TextBoxInfo& text_box) {
  PhysicalRect absolute_coords_text_box_rect =
      layout_object->LocalToAbsoluteRect(text_box.local_rect);
  LocalFrameView* local_frame_view = layout_object->GetFrameView();
  return local_frame_view ? local_frame_view->ConvertToRootFrame(
                                absolute_coords_text_box_rect)
                          : absolute_coords_text_box_rect;
}

}  // namespace

InspectorHighlightConfig::InspectorHighlightConfig()
    : show_info(false),
      show_styles(false),
      show_rulers(false),
      show_extension_lines(false),
      show_accessibility_info(true),
      color_format(ColorFormat::kHex) {}

InspectorHighlight::InspectorHighlight(float scale)
    : InspectorHighlightBase(scale),
      show_rulers_(false),
      show_extension_lines_(false),
      show_accessibility_info_(true),
      color_format_(ColorFormat::kHex) {}

InspectorSourceOrderConfig::InspectorSourceOrderConfig() = default;

LineStyle::LineStyle() = default;

BoxStyle::BoxStyle() = default;

InspectorGridHighlightConfig::InspectorGridHighlightConfig()
    : show_grid_extension_lines(false),
      grid_border_dash(false),
      row_line_dash(false),
      column_line_dash(false),
      show_positive_line_numbers(false),
      show_negative_line_numbers(false),
      show_area_names(false),
      show_line_names(false),
      show_track_sizes(false) {}

InspectorFlexContainerHighlightConfig::InspectorFlexContainerHighlightConfig() =
    default;

InspectorFlexItemHighlightConfig::InspectorFlexItemHighlightConfig() = default;

InspectorHighlightBase::InspectorHighlightBase(float scale)
    : highlight_paths_(protocol::ListValue::create()), scale_(scale) {}

InspectorHighlightBase::InspectorHighlightBase(Node* node)
    : highlight_paths_(protocol::ListValue::create()), scale_(1.f) {
  DCHECK(!DisplayLockUtilities::LockedAncestorPreventingPaint(*node));
  LocalFrameView* frame_view = node->GetDocument().View();
  if (frame_view)
    scale_ = DeviceScaleFromFrameView(frame_view);
}

bool InspectorHighlightBase::BuildNodeQuads(Node* node,
                                            gfx::QuadF* content,
                                            gfx::QuadF* padding,
                                            gfx::QuadF* border,
                                            gfx::QuadF* margin) {
  LayoutObject* layout_object = node->GetLayoutObject();
  if (!layout_object)
    return false;

  LocalFrameView* containing_view = layout_object->GetFrameView();
  if (!containing_view)
    return false;
  if (!layout_object->IsBox() && !layout_object->IsLayoutInline() &&
      !layout_object->IsText()) {
    return false;
  }

  PhysicalRect content_box;
  PhysicalRect padding_box;
  PhysicalRect border_box;
  PhysicalRect margin_box;

  if (const auto* layout_text = DynamicTo<LayoutText>(layout_object)) {
    PhysicalRect text_rect = layout_text->VisualOverflowRect();
    content_box = text_rect;
    padding_box = text_rect;
    border_box = text_rect;
    margin_box = text_rect;
  } else if (const auto* layout_box = DynamicTo<LayoutBox>(layout_object)) {
    content_box = layout_box->PhysicalContentBoxRect();

    // Include scrollbars and gutters in the padding highlight.
    padding_box = layout_box->PhysicalPaddingBoxRect();
    padding_box.Expand(layout_box->ComputeScrollbars());

    border_box = layout_box->PhysicalBorderBoxRect();

    margin_box = border_box;
    margin_box.Expand(layout_box->MarginOutsets());
    margin_box.size.ClampNegativeToZero();
  } else if (const auto* layout_inline =
                 DynamicTo<LayoutInline>(layout_object)) {
    border_box = layout_inline->PhysicalLinesBoundingBox();
    if (layout_inline->CanvasForDrawingLayoutObject()) {
      border_box.offset = PhysicalOffset();
    }

    padding_box = border_box;
    padding_box.Contract(layout_inline->BorderOutsets());
    padding_box.size.ClampNegativeToZero();

    content_box = padding_box;
    content_box.Contract(layout_inline->PaddingOutsets());
    content_box.size.ClampNegativeToZero();

    // Ignore top/bottom margins for inlines.
    const PhysicalBoxStrut margins = layout_inline->MarginOutsets();
    margin_box = PhysicalRect(border_box.X() - margins.left, border_box.Y(),
                              border_box.Width() + margins.HorizontalSum(),
                              border_box.Height());
    margin_box.size.ClampNegativeToZero();
  } else {
    NOTREACHED();
  }

  *content = layout_object->LocalRectToAbsoluteQuad(content_box);
  *padding = layout_object->LocalRectToAbsoluteQuad(padding_box);
  *border = layout_object->LocalRectToAbsoluteQuad(border_box);
  *margin = layout_object->LocalRectToAbsoluteQuad(margin_box);

  FrameQuadToViewport(containing_view, *content);
  FrameQuadToViewport(containing_view, *padding);
  FrameQuadToViewport(containing_view, *border);
  FrameQuadToViewport(containing_view, *margin);

  return true;
}

void InspectorHighlightBase::AppendQuad(const gfx::QuadF& quad,
                                        const Color& fill_color,
                                        const Color& outline_color,
                                        const String& name) {
  Path path = QuadToPath(quad);
  HighlightPathBuilder builder;
  builder.AppendPath(path, scale_);
  AppendPath(builder.Release(), fill_color, outline_color, name);
}

void InspectorHighlightBase::AppendPath(
    std::unique_ptr<protocol::ListValue> path,
    const Color& fill_color,
    const Color& outline_color,
    const String& name) {
  std::unique_ptr<protocol::DictionaryValue> object =
      protocol::DictionaryValue::create();
  object->setValue("path", std::move(path));
  object->setString("fillColor", fill_color.SerializeAsCSSColor());
  if (outline_color != Color::kTransparent)
    object->setString("outlineColor", outline_color.SerializeAsCSSColor());
  if (!name.empty())
    object->setString("name", name);
  highlight_paths_->pushValue(std::move(object));
}

InspectorSourceOrderHighlight::InspectorSourceOrderHighlight(
    Node* node,
    Color outline_color,
    int source_order_position)
    : InspectorHighlightBase(node),
      source_order_position_(source_order_position) {
  gfx::QuadF content, padding, border, margin;
  if (!BuildNodeQuads(node, &content, &padding, &border, &margin))
    return;
  AppendQuad(border, Color::kTransparent, outline_color, "border");
}

std::unique_ptr<protocol::DictionaryValue>
InspectorSourceOrderHighlight::AsProtocolValue() const {
  std::unique_ptr<protocol::DictionaryValue> object =
      protocol::DictionaryValue::create();
  object->setValue("paths", highlight_paths_->clone());
  object->setInteger("sourceOrder", source_order_position_);
  return object;
}

// static
InspectorSourceOrderConfig InspectorSourceOrderHighlight::DefaultConfig() {
  InspectorSourceOrderConfig config;
  config.parent_outline_color = Color(224, 90, 183, 1);
  config.child_outline_color = Color(0, 120, 212, 1);
  return config;
}

InspectorHighlight::InspectorHighlight(
    Node* node,
    const InspectorHighlightConfig& highlight_config,
    const InspectorHighlightContrastInfo& node_contrast,
    bool append_element_info,
    bool append_distance_info,
    NodeContentVisibilityState content_visibility_state)
    : InspectorHighlightBase(node),
      show_rulers_(highlight_config.show_rulers),
      show_extension_lines_(highlight_config.show_extension_lines),
      show_accessibility_info_(highlight_config.show_accessibility_info),
      color_format_(highlight_config.color_format) {
  DCHECK_GE(node->GetDocument().Lifecycle().GetState(),
            DocumentLifecycle::kLayoutClean);
  AppendPathsForShapeOutside(node, highlight_config);
  AppendNodeHighlight(node, highlight_config);
  auto* text_node = DynamicTo<Text>(node);
  auto* element = DynamicTo<Element>(node);
  if (append_element_info && element)
    element_info_ = BuildElementInfo(element);
  else if (append_element_info && text_node)
    element_info_ = BuildTextNodeInfo(text_node);
  if (element && element_info_ && highlight_config.show_styles) {
    AppendStyleInfo(element, element_info_.get(), node_contrast,
                    highlight_config.contrast_algorithm);
  }

  if (element_info_) {
    switch (content_visibility_state) {
      case NodeContentVisibilityState::kNone:
        break;
      case NodeContentVisibilityState::kIsLocked:
        element_info_->setBoolean("isLocked", true);
        break;
      case NodeContentVisibilityState::kIsLockedAncestor:
        element_info_->setBoolean("isLockedAncestor", true);
        break;
    }

    element_info_->setBoolean("showAccessibilityInfo",
                              show_accessibility_info_);
  }

  if (append_distance_info)
    AppendDistanceInfo(node);
}

InspectorHighlight::~InspectorHighlight() = default;

void InspectorHighlight::AppendDistanceInfo(Node* node) {
  if (!InspectorHighlight::GetBoxModel(node, &model_, false))
    return;
  boxes_ = std::make_unique<protocol::Array<protocol::Array<double>>>();
  computed_style_ = protocol::DictionaryValue::create();

  node->GetDocument().UpdateStyleAndLayoutForNode(
      node, DocumentUpdateReason::kInspector);
  LayoutObject* layout_object = node->GetLayoutObject();
  if (!layout_object)
    return;

  if (Element* element = DynamicTo<Element>(node)) {
    CSSComputedStyleDeclaration* style =
        MakeGarbageCollected<CSSComputedStyleDeclaration>(element, true);
    for (unsigned i = 0; i < style->length(); ++i) {
      AtomicString name(style->item(i));
      const CSSValue* value = style->GetPropertyCSSValue(
          CssPropertyID(element->GetExecutionContext(), name));
      if (!value) {
        continue;
      }
      if (value->IsColorValue()) {
        Color color = static_cast<const cssvalue::CSSColor*>(value)->Value();
        computed_style_->setString(name, ToHEXA(color));
      } else {
        computed_style_->setString(name, value->CssText());
      }
    }
  }

  VisitAndCollectDistanceInfo(&(node->GetDocument()));
  PhysicalRect document_rect(
      node->GetDocument().GetLayoutView()->DocumentRect());
  LocalFrameView* local_frame_view = node->GetDocument().View();
  boxes_->emplace_back(
      RectForPhysicalRect(local_frame_view->ConvertToRootFrame(document_rect)));
}

void InspectorHighlight::VisitAndCollectDistanceInfo(Node* node) {
  LayoutObject* layout_object = node->GetLayoutObject();
  if (layout_object)
    AddLayoutBoxToDistanceInfo(layout_object);

  if (auto* element = DynamicTo<Element>(node)) {
    if (element->GetPseudoId()) {
      if (layout_object)
        VisitAndCollectDistanceInfo(element->GetPseudoId(), layout_object);
    } else {
      for (PseudoId pseudo_id :
           {kPseudoIdFirstLetter, kPseudoIdScrollMarkerGroupBefore,
            kPseudoIdCheckMark, kPseudoIdBefore, kPseudoIdAfter,
            kPseudoIdExpandIcon, kPseudoIdPickerIcon, kPseudoIdInterestButton,
            kPseudoIdScrollMarkerGroupAfter, kPseudoIdScrollMarker,
            kPseudoIdScrollButtonBlockStart, kPseudoIdScrollButtonInlineStart,
            kPseudoIdScrollButtonInlineEnd, kPseudoIdScrollButtonBlockEnd}) {
        if (Node* pseudo_node = element->GetPseudoElement(pseudo_id))
          VisitAndCollectDistanceInfo(pseudo_node);
      }
    }
  }

  if (!node->IsContainerNode())
    return;
  for (Node* child = blink::dom_traversal_utils::FirstChild(*node, false);
       child; child = blink::dom_traversal_utils::NextSibling(*child, false)) {
    VisitAndCollectDistanceInfo(child);
  }
}

void InspectorHighlight::VisitAndCollectDistanceInfo(
    PseudoId pseudo_id,
    LayoutObject* layout_object) {
  if (pseudo_id == kPseudoIdNone)
    return;
  for (LayoutObject* child = layout_object->SlowFirstChild(); child;
       child = child->NextSibling()) {
    if (child->IsAnonymous())
      AddLayoutBoxToDistanceInfo(child);
  }
}

void InspectorHighlight::AddLayoutBoxToDistanceInfo(
    LayoutObject* layout_object) {
  if (layout_object->IsText()) {
    auto* layout_text = To<LayoutText>(layout_object);
    for (const auto& text_box : layout_text->GetTextBoxInfo()) {
      PhysicalRect text_rect(
          TextFragmentRectInRootFrame(layout_object, text_box));
      boxes_->emplace_back(RectForPhysicalRect(text_rect));
    }
  } else {
    PhysicalRect rect(RectInRootFrame(layout_object));
    boxes_->emplace_back(RectForPhysicalRect(rect));
  }
}

void InspectorHighlight::AppendEventTargetQuads(
    Node* event_target_node,
    const InspectorHighlightConfig& highlight_config) {
  if (event_target_node->GetLayoutObject()) {
    gfx::QuadF border, unused;
    if (BuildNodeQuads(event_target_node, &unused, &unused, &border, &unused))
      AppendQuad(border, highlight_config.event_target);
  }
}

void InspectorHighlight::AppendPathsForShapeOutside(
    Node* node,
    const InspectorHighlightConfig& config) {
  Shape::DisplayPaths paths;
  gfx::QuadF bounds_quad;

  const ShapeOutsideInfo* shape_outside_info =
      ShapeOutsideInfoForNode(node, &paths, &bounds_quad);
  if (!shape_outside_info)
    return;

  if (!paths.shape.length()) {
    AppendQuad(bounds_quad, config.shape);
    return;
  }

  AppendPath(ShapePathBuilder::BuildPath(
                 *node->GetDocument().View(), *node->GetLayoutObject(),
                 *shape_outside_info, paths.shape, scale_),
             config.shape, Color::kTransparent);
  if (paths.margin_shape.length()) {
    AppendPath(ShapePathBuilder::BuildPath(
                   *node->GetDocument().View(), *node->GetLayoutObject(),
                   *shape_outside_info, paths.margin_shape, scale_),
               config.shape_margin, Color::kTransparent);
  }
}

void InspectorHighlight::AppendNodeHighlight(
    Node* node,
    const InspectorHighlightConfig& highlight_config) {
  LayoutObject* layout_object = node->GetLayoutObject();
  if (!layout_object)
    return;

  Vector<gfx::QuadF> svg_quads;
  if (BuildSVGQuads(node, svg_quads)) {
    for (wtf_size_t i = 0; i < svg_quads.size(); ++i) {
      AppendQuad(svg_quads[i], highlight_config.content,
                 highlight_config.content_outline);
    }
    return;
  }

  gfx::QuadF content, padding, border, margin;
  if (!BuildNodeQuads(node, &content, &padding, &border, &margin))
    return;
  AppendQuad(content, highlight_config.content,
             highlight_config.content_outline, "content");
  AppendQuad(padding, highlight_config.padding, Color::kTransparent, "padding");
  AppendQuad(border, highlight_config.border, Color::kTransparent, "border");
  AppendQuad(margin, highlight_config.margin, Color::kTransparent, "margin");

  // Don't append node's grid / flex info if it's locked since those values may
  // not be generated yet.
  if (auto* context = layout_object->GetDisplayLockContext()) {
    if (context->IsLocked())
      return;
  }

  if (highlight_config.css_grid != Color::kTransparent ||
      highlight_config.grid_highlight_config) {
    grid_info_ = protocol::ListValue::create();
    if (layout_object->IsLayoutGridOrGridLanes()) {
      grid_info_->pushValue(
          BuildGridInfo(To<Element>(node), highlight_config, scale_, true));
    }
  }

  if (highlight_config.flex_container_highlight_config) {
    flex_container_info_ = protocol::ListValue::create();
    // Some objects are flexible boxes even though display:flex is not set, we
    // need to avoid those.
    if (IsLayoutNGFlexibleBox(*layout_object)) {
      flex_container_info_->pushValue(BuildFlexContainerInfo(
          To<Element>(node),
          *(highlight_config.flex_container_highlight_config), scale_));
    }
  }

  if (highlight_config.flex_item_highlight_config) {
    flex_item_info_ = protocol::ListValue::create();
    if (IsLayoutNGFlexItem(*layout_object)) {
      flex_item_info_->pushValue(BuildFlexItemInfo(
          To<Element>(node), *(highlight_config.flex_item_highlight_config),
          scale_));
    }
  }

  if (highlight_config.container_query_container_highlight_config) {
    container_query_container_info_ = protocol::ListValue::create();
    container_query_container_info_->pushValue(BuildContainerQueryContainerInfo(
        node, *(highlight_config.container_query_container_highlight_config),
        scale_));
  }

  if (highlight_config.imcb_highlight_config &&
      layout_object->IsOutOfFlowPositioned() && IsA<Element>(node)) {
    imcb_info_ = protocol::ListValue::create();
    if (auto info =
            BuildImcbInfo(To<Element>(node),
                          *highlight_config.imcb_highlight_config, scale_)) {
      imcb_info_->pushValue(std::move(info));
    }
  }
}

std::unique_ptr<protocol::DictionaryValue> InspectorHighlight::AsProtocolValue()
    const {
  std::unique_ptr<protocol::DictionaryValue> object =
      protocol::DictionaryValue::create();
  object->setValue("paths", highlight_paths_->clone());
  object->setBoolean("showRulers", show_rulers_);
  object->setBoolean("showExtensionLines", show_extension_lines_);
  object->setBoolean("showAccessibilityInfo", show_accessibility_info_);
  switch (color_format_) {
    case ColorFormat::kRgb:
      object->setString("colorFormat", "rgb");
      break;
    case ColorFormat::kHsl:
      object->setString("colorFormat", "hsl");
      break;
    case ColorFormat::kHwb:
      object->setString("colorFormat", "hwb");
      break;
    case ColorFormat::kHex:
      object->setString("colorFormat", "hex");
      break;
  }

  if (model_) {
    std::unique_ptr<protocol::DictionaryValue> distance_info =
        protocol::DictionaryValue::create();
    distance_info->setArray(
        "boxes",
        protocol::ValueConversions<std::vector<
            std::unique_ptr<std::vector<double>>>>::toValue(boxes_.get()));
    distance_info->setArray(
        "content", protocol::ValueConversions<std::vector<double>>::toValue(
                       model_->getContent()));
    distance_info->setArray(
        "padding", protocol::ValueConversions<std::vector<double>>::toValue(
                       model_->getPadding()));
    distance_info->setArray(
        "border", protocol::ValueConversions<std::vector<double>>::toValue(
                      model_->getBorder()));
    distance_info->setValue("style", computed_style_->clone());
    object->setValue("distanceInfo", std::move(distance_info));
  }
  if (element_info_)
    object->setValue("elementInfo", element_info_->clone());
  if (grid_info_ && grid_info_->size() > 0)
    object->setValue("gridInfo", grid_info_->clone());
  if (flex_container_info_ && flex_container_info_->size() > 0)
    object->setValue("flexInfo", flex_container_info_->clone());
  if (flex_item_info_ && flex_item_info_->size() > 0)
    object->setValue("flexItemInfo", flex_item_info_->clone());
  if (container_query_container_info_ &&
      container_query_container_info_->size() > 0) {
    object->setValue("containerQueryInfo",
                     container_query_container_info_->clone());
  }
  if (imcb_info_ && imcb_info_->size() > 0) {
    object->setValue("imcbInfo", imcb_info_->clone());
  }
  return object;
}

// static
bool InspectorHighlight::GetBoxModel(
    Node* node,
    std::unique_ptr<protocol::DOM::BoxModel>* model,
    bool use_absolute_zoom) {
  node->GetDocument().UpdateStyleAndLayoutForNode(
      node, DocumentUpdateReason::kInspector);
  LayoutObject* layout_object = node->GetLayoutObject();
  LocalFrameView* view = node->GetDocument().View();
  if (!layout_object || !view)
    return false;

  gfx::QuadF content, padding, border, margin;
  Vector<gfx::QuadF> svg_quads;
  if (BuildSVGQuads(node, svg_quads)) {
    if (!svg_quads.size())
      return false;
    content = svg_quads[0];
    padding = svg_quads[0];
    border = svg_quads[0];
    margin = svg_quads[0];
  } else if (!BuildNodeQuads(node, &content, &padding, &border, &margin)) {
    return false;
  }

  if (use_absolute_zoom) {
    absolute_zoom::AdjustQuadMaybeExcludingCssZoom(content, *layout_object);
    absolute_zoom::AdjustQuadMaybeExcludingCssZoom(padding, *layout_object);
    absolute_zoom::AdjustQuadMaybeExcludingCssZoom(border, *layout_object);
    absolute_zoom::AdjustQuadMaybeExcludingCssZoom(margin, *layout_object);
  }

  float scale = PageScaleFromFrameView(view);
  content.Scale(scale, scale);
  padding.Scale(scale, scale);
  border.Scale(scale, scale);
  margin.Scale(scale, scale);

  gfx::Rect bounding_box =
      view->ConvertToRootFrame(layout_object->AbsoluteBoundingBoxRect());
  auto* model_object = DynamicTo<LayoutBoxModelObject>(layout_object);

  *model = protocol::DOM::BoxModel::create()
               .setContent(BuildArrayForQuad(content))
               .setPadding(BuildArrayForQuad(padding))
               .setBorder(BuildArrayForQuad(border))
               .setMargin(BuildArrayForQuad(margin))
               .setWidth(model_object
                             ? absolute_zoom::AdjustLayoutUnit(
                                   model_object->OffsetWidth(), *model_object)
                                   .Round()
                             : bounding_box.width())
               .setHeight(model_object
                              ? absolute_zoom::AdjustLayoutUnit(
                                    model_object->OffsetHeight(), *model_object)
                                    .Round()
                              : bounding_box.height())
               .build();

  Shape::DisplayPaths paths;
  gfx::QuadF bounds_quad;
  protocol::ErrorSupport errors;
  if (const ShapeOutsideInfo* shape_outside_info =
          ShapeOutsideInfoForNode(node, &paths, &bounds_quad)) {
    auto shape = ShapePathBuilder::BuildPath(
        *view, *layout_object, *shape_outside_info, paths.shape, 1.f);
    auto margin_shape = ShapePathBuilder::BuildPath(
        *view, *layout_object, *shape_outside_info, paths.margin_shape, 1.f);
    (*model)->setShapeOutside(
        protocol::DOM::ShapeOutsideInfo::create()
            .setBounds(BuildArrayForQuad(bounds_quad))
            .setShape(protocol::ValueConversions<
                      protocol::Array<protocol::Value>>::fromValue(shape.get(),
                                                                   &errors))
            .setMarginShape(
                protocol::ValueConversions<protocol::Array<protocol::Value>>::
                    fromValue(margin_shape.get(), &errors))
            .build());
  }

  return true;
}

// static
bool InspectorHighlight::BuildSVGQuads(Node* node, Vector<gfx::QuadF>& quads) {
  LayoutObject* layout_object = node->GetLayoutObject();
  if (!layout_object)
    return false;
  if (!layout_object->GetNode() || !layout_object->GetNode()->IsSVGElement() ||
      layout_object->IsSVGRoot())
    return false;
  CollectQuads(node, false /* adjust_for_absolute_zoom */, quads);
  return true;
}

// static
bool InspectorHighlight::GetContentQuads(
    Node* node,
    std::unique_ptr<protocol::Array<protocol::Array<double>>>* result) {
  // Without this, the quads are stale until the next lifecycle update, which
  // a page without rendering frames, such as a background tab, does not get.
  node->GetDocument().UpdateStyleAndLayoutForNode(
      node, DocumentUpdateReason::kInspector);
  LocalFrameView* view = node->GetDocument().View();
  if (!view)
    return false;
  Vector<gfx::QuadF> quads;
  CollectQuads(node, true /* adjust_for_absolute_zoom */, quads);
  BuildArrayForQuads(view, quads, result);
  return true;
}

// static
bool InspectorHighlight::GetVisibleContentQuads(
    Element* element,
    std::unique_ptr<protocol::Array<protocol::Array<double>>>* result,
    double* intersection_ratio) {
  Document& document = element->GetDocument();
  LocalFrameView* view = document.View();
  if (!view) {
    return false;
  }
  // The lifecycle update below skips throttled frames (such as hidden
  // cross-origin iframes) and locked content-visibility subtrees.
  // UpdateStyleAndLayoutForNode() lays out the element's document and its
  // ancestor documents even when throttled, and forces layout through display
  // locks around the element, as GetContentQuads() does.
  document.UpdateStyleAndLayoutForNode(element,
                                       DocumentUpdateReason::kInspector);
  // With clean paint properties, IntersectionGeometry maps with the
  // GeometryMapper, as it does for IntersectionObserver. This runs
  // synchronously, so it also works for a page that produces no frames.
  view->UpdateAllLifecyclePhasesExceptPaint(DocumentUpdateReason::kInspector);

  // The implicit root, as for an IntersectionObserver without a root. Without
  // kShouldConvertToCSSPixels, the intersection rect is in absolute
  // coordinates of the element's document, as the quads are in CollectQuads.
  std::optional<IntersectionGeometry::RootGeometry> root_geometry;
  IntersectionGeometry geometry(
      /*root=*/nullptr, *element, /*root_margin=*/{}, /*thresholds=*/{0},
      /*target_margin=*/{}, /*scroll_margin=*/{}, IntersectionGeometry::Flags(),
      root_geometry);
  Vector<gfx::QuadF> quads;
  if (geometry.DidComputeGeometry() && !geometry.IntersectionRect().IsEmpty()) {
    gfx::RectF clip_rect = geometry.IntersectionRect();
    CollectQuads(element, true /* adjust_for_absolute_zoom */, quads,
                 &clip_rect);
  }
  *intersection_ratio = geometry.IntersectionRatio();
  BuildArrayForQuads(view, quads, result);
  return true;
}

std::unique_ptr<protocol::DictionaryValue> InspectorGridHighlight(
    Node* node,
    const InspectorGridHighlightConfig& config) {
  if (DisplayLockUtilities::LockedAncestorPreventingPaint(*node)) {
    // Skip if node is part of display locked tree.
    return nullptr;
  }

  LocalFrameView* frame_view = node->GetDocument().View();
  if (!frame_view)
    return nullptr;

  float scale = DeviceScaleFromFrameView(frame_view);
  const LayoutBox* grid_object = ContentLayoutBoxFromNode(node);
  if (!grid_object || !grid_object->IsLayoutGridOrGridLanes()) {
    return nullptr;
  }

  std::unique_ptr<protocol::DictionaryValue> grid_info =
      BuildGridInfo(To<Element>(node), config, scale, true);
  return grid_info;
}

std::unique_ptr<protocol::DictionaryValue> InspectorFlexContainerHighlight(
    Node* node,
    const InspectorFlexContainerHighlightConfig& config) {
  if (DisplayLockUtilities::LockedAncestorPreventingPaint(*node)) {
    // Skip if node is part of display locked tree.
    return nullptr;
  }

  LocalFrameView* frame_view = node->GetDocument().View();
  if (!frame_view)
    return nullptr;

  float scale = DeviceScaleFromFrameView(frame_view);
  LayoutObject* layout_object = ContentLayoutBoxFromNode(node);
  if (!layout_object || !IsLayoutNGFlexibleBox(*layout_object)) {
    return nullptr;
  }

  return BuildFlexContainerInfo(To<Element>(node), config, scale);
}

namespace {

String SnapStopValue(cc::SnapStop stop) {
  switch (stop) {
    case cc::SnapStop::kNormal:
      return "normal";
    case cc::SnapStop::kAlways:
      return "always";
    case cc::SnapStop::kBefore:
      return "before";
  }
  NOTREACHED();
}

}  // namespace

std::unique_ptr<protocol::DictionaryValue> BuildSnapContainerInfo(Node* node) {
  if (!node)
    return nullptr;

  // If scroll snapping is enabled for the document element, we should use
  // document's layout box for reading snap areas.
  LayoutBox* layout_box = node == node->GetDocument().documentElement()
                              ? node->GetDocument().GetLayoutBoxForScrolling()
                              : node->GetLayoutBox();

  if (!layout_box)
    return nullptr;

  LocalFrameView* containing_view = node->GetDocument().View();

  if (!containing_view)
    return nullptr;

  auto* scrollable_area = layout_box->GetScrollableArea();
  if (!scrollable_area)
    return nullptr;

  std::unique_ptr<protocol::DictionaryValue> scroll_snap_info =
      protocol::DictionaryValue::create();
  auto scroll_position = scrollable_area->ScrollPosition();
  auto* container_data = scrollable_area->GetSnapContainerData();

  if (!container_data)
    return nullptr;

  gfx::QuadF snapport_quad =
      layout_box->LocalToAbsoluteQuad(gfx::QuadF(container_data->rect()));
  scroll_snap_info->setValue("snapport",
                             BuildPathFromQuad(containing_view, snapport_quad));

  auto padding_box = layout_box->PhysicalPaddingBoxRect();
  gfx::QuadF padding_box_quad =
      layout_box->LocalRectToAbsoluteQuad(padding_box);
  scroll_snap_info->setValue(
      "paddingBox", BuildPathFromQuad(containing_view, padding_box_quad));

  auto snap_type = container_data->scroll_snap_type();
  std::unique_ptr<protocol::ListValue> result_areas =
      protocol::ListValue::create();
  std::vector<cc::SnapAreaData> snap_area_items;
  snap_area_items.reserve(container_data->size());
  for (size_t i = 0; i < container_data->size(); i++) {
    cc::SnapAreaData data = container_data->at(i);
    data.rect.Offset(-scroll_position.x(), -scroll_position.y());
    snap_area_items.push_back(std::move(data));
  }

  std::sort(snap_area_items.begin(), snap_area_items.end(),
            [](const cc::SnapAreaData& a, const cc::SnapAreaData& b) -> bool {
              return a.rect.origin() < b.rect.origin();
            });

  for (const auto& data : snap_area_items) {
    std::unique_ptr<protocol::DictionaryValue> result_area =
        protocol::DictionaryValue::create();

    gfx::QuadF area_quad =
        layout_box->LocalToAbsoluteQuad(gfx::QuadF(data.rect));
    result_area->setValue("path",
                          BuildPathFromQuad(containing_view, area_quad));

    Node* area_node = DOMNodeIds::NodeForId(
        DOMNodeIdFromCompositorElementId(data.element_id));
    DCHECK(area_node);
    if (!area_node)
      continue;

    std::optional<gfx::QuadF> area_box_quad;
    if (auto* area_layout_box = area_node->GetLayoutBox()) {
      area_box_quad = area_layout_box->LocalRectToAbsoluteQuad(
          area_layout_box->PhysicalBorderBoxRect());
    } else if (auto* column_pseudo =
                   DynamicTo<ColumnPseudoElement>(area_node)) {
      // ::column pseudo-elements have no layout box; their box is the column
      // rect, which is in the scrolling contents of a scrollable multicol
      // container.
      if (LayoutBox* multicol_box = ContentLayoutBoxFromNode(
              &column_pseudo->UltimateOriginatingElement())) {
        gfx::RectF column_rect(column_pseudo->ColumnRect());
        if (multicol_box->IsScrollContainer()) {
          column_rect.Offset(
              -multicol_box->GetScrollableArea()->GetScrollOffset());
        }
        area_box_quad =
            multicol_box->LocalToAbsoluteQuad(gfx::QuadF(column_rect));
      }
    }
    DCHECK(area_box_quad);
    if (!area_box_quad) {
      continue;
    }
    result_area->setValue("borderBox",
                          BuildPathFromQuad(containing_view, *area_box_quad));

    BuildSnapAlignment(snap_type, data.scroll_snap_align.alignment_block,
                       data.scroll_snap_align.alignment_inline, result_area);
    // scroll-snap-stop. Omit "normal". "always" and "before" are required
    // stops. A length value is not represented in cc::SnapStop yet.
    if (data.snap_stop != cc::SnapStop::kNormal) {
      result_area->setString("snapStop", SnapStopValue(data.snap_stop));
    }

    result_areas->pushValue(std::move(result_area));
  }
  scroll_snap_info->setArray("snapAreas", std::move(result_areas));

  return scroll_snap_info;
}

std::unique_ptr<protocol::DictionaryValue> InspectorScrollSnapHighlight(
    Node* node,
    const InspectorScrollSnapContainerHighlightConfig& config) {
  std::unique_ptr<protocol::DictionaryValue> scroll_snap_info =
      BuildSnapContainerInfo(node);

  if (!scroll_snap_info)
    return nullptr;

  AppendLineStyleConfig(config.snapport_border, scroll_snap_info,
                        "snapportBorder");
  AppendLineStyleConfig(config.snap_area_border, scroll_snap_info,
                        "snapAreaBorder");
  scroll_snap_info->setString("scrollMarginColor",
                              config.scroll_margin_color.SerializeAsCSSColor());
  scroll_snap_info->setString(
      "scrollPaddingColor", config.scroll_padding_color.SerializeAsCSSColor());

  return scroll_snap_info;
}

Vector<gfx::QuadF> GetContainerQueryingDescendantQuads(Element* container) {
  Vector<gfx::QuadF> descendant_quads;
  for (Element* descendant :
       InspectorDOMAgent::GetContainerQueryingDescendants(container)) {
    LayoutBox* layout_box = descendant->GetLayoutBox();
    if (!layout_box)
      continue;
    auto content_box = layout_box->PhysicalContentBoxRect();
    gfx::QuadF content_quad = layout_box->LocalRectToAbsoluteQuad(content_box);
    descendant_quads.push_back(content_quad);
  }

  return descendant_quads;
}

std::unique_ptr<protocol::DictionaryValue> BuildContainerQueryContainerInfo(
    Node* node,
    const InspectorContainerQueryContainerHighlightConfig&
        container_query_container_highlight_config,
    float scale) {
  if (!node)
    return nullptr;

  LayoutBox* layout_box = node->GetLayoutBox();
  if (!layout_box)
    return nullptr;

  LocalFrameView* containing_view = node->GetDocument().View();
  if (!containing_view)
    return nullptr;

  std::unique_ptr<protocol::DictionaryValue> container_query_container_info =
      protocol::DictionaryValue::create();

  HighlightPathBuilder container_builder;
  auto content_box = layout_box->PhysicalContentBoxRect();
  gfx::QuadF content_quad = layout_box->LocalRectToAbsoluteQuad(content_box);
  FrameQuadToViewport(containing_view, content_quad);
  container_builder.AppendPath(QuadToPath(content_quad), scale);
  container_query_container_info->setValue("containerBorder",
                                           container_builder.Release());

  auto* element = DynamicTo<Element>(node);
  bool include_descendants =
      container_query_container_highlight_config.descendant_border &&
      !container_query_container_highlight_config.descendant_border
           ->IsFullyTransparent();
  if (element && include_descendants) {
    std::unique_ptr<protocol::ListValue> descendants_info =
        protocol::ListValue::create();
    for (auto& descendant_quad : GetContainerQueryingDescendantQuads(element)) {
      std::unique_ptr<protocol::DictionaryValue> descendant_info =
          protocol::DictionaryValue::create();
      descendant_info->setValue(
          "descendantBorder",
          BuildPathFromQuad(containing_view, descendant_quad));
      descendants_info->pushValue(std::move(descendant_info));
    }
    container_query_container_info->setArray("queryingDescendants",
                                             std::move(descendants_info));
  }

  container_query_container_info->setValue(
      "containerQueryContainerHighlightConfig",
      BuildContainerQueryContainerHighlightConfigInfo(
          container_query_container_highlight_config));

  return container_query_container_info;
}

std::unique_ptr<protocol::DictionaryValue> BuildIsolatedElementInfo(
    Element& element,
    const InspectorIsolationModeHighlightConfig& config,
    float scale) {
  LayoutBox* layout_box = element.GetLayoutBox();
  if (!layout_box)
    return nullptr;

  LocalFrameView* containing_view = element.GetDocument().View();
  if (!containing_view)
    return nullptr;

  auto isolated_element_info = protocol::DictionaryValue::create();

  const PhysicalRect content_rect = layout_box->PhysicalContentBoxRect();
  gfx::QuadF element_box_quad =
      layout_box->LocalRectToAbsoluteQuad(content_rect);
  FrameQuadToViewport(containing_view, element_box_quad);
  isolated_element_info->setDouble("currentX", element_box_quad.p1().x());
  isolated_element_info->setDouble("currentY", element_box_quad.p1().y());

  // Isolation mode's resizer size should be consistent with
  // Device Mode's resizer size, which is 20px.
  const LayoutUnit resizer_size(20 / scale);
  PhysicalRect width_resizer_box(content_rect.Right(), content_rect.Y(),
                                 resizer_size, content_rect.Height());
  isolated_element_info->setValue(
      "widthResizerBorder",
      BuildPathFromQuad(containing_view, layout_box->LocalRectToAbsoluteQuad(
                                             width_resizer_box)));

  PhysicalRect height_resizer_box(content_rect.X(), content_rect.Bottom(),
                                  content_rect.Width(), resizer_size);
  isolated_element_info->setValue(
      "heightResizerBorder",
      BuildPathFromQuad(containing_view, layout_box->LocalRectToAbsoluteQuad(
                                             height_resizer_box)));

  PhysicalRect bidirection_resizer_box(
      content_rect.Right(), content_rect.Bottom(), resizer_size, resizer_size);
  isolated_element_info->setValue(
      "bidirectionResizerBorder",
      BuildPathFromQuad(containing_view, layout_box->LocalRectToAbsoluteQuad(
                                             bidirection_resizer_box)));

  CSSComputedStyleDeclaration* style =
      MakeGarbageCollected<CSSComputedStyleDeclaration>(&element, true);
  const CSSValue* width = style->GetPropertyCSSValue(CSSPropertyID::kWidth);
  if (width && width->IsNumericLiteralValue()) {
    isolated_element_info->setDouble(
        "currentWidth", To<CSSNumericLiteralValue>(width)->DoubleValue());
  }
  const CSSValue* height = style->GetPropertyCSSValue(CSSPropertyID::kHeight);
  if (height && height->IsNumericLiteralValue()) {
    isolated_element_info->setDouble(
        "currentHeight", To<CSSNumericLiteralValue>(height)->DoubleValue());
  }

  isolated_element_info->setValue(
      "isolationModeHighlightConfig",
      BuildIsolationModeHighlightConfigInfo(config));

  return isolated_element_info;
}

std::unique_ptr<protocol::DictionaryValue> InspectorContainerQueryHighlight(
    Node* node,
    const InspectorContainerQueryContainerHighlightConfig& config) {
  LocalFrameView* frame_view = node->GetDocument().View();
  if (!frame_view)
    return nullptr;

  std::unique_ptr<protocol::DictionaryValue> container_query_container_info =
      BuildContainerQueryContainerInfo(node, config,
                                       DeviceScaleFromFrameView(frame_view));

  if (!container_query_container_info)
    return nullptr;

  return container_query_container_info;
}

std::unique_ptr<protocol::DictionaryValue> InspectorIsolatedElementHighlight(
    Element* element,
    const InspectorIsolationModeHighlightConfig& config) {
  LocalFrameView* frame_view = element->GetDocument().View();
  if (!frame_view)
    return nullptr;

  std::unique_ptr<protocol::DictionaryValue> isolated_element_info =
      BuildIsolatedElementInfo(*element, config,
                               DeviceScaleFromFrameView(frame_view));

  if (!isolated_element_info)
    return nullptr;

  isolated_element_info->setInteger("highlightIndex", config.highlight_index);
  return isolated_element_info;
}

std::unique_ptr<protocol::DictionaryValue> BuildImcbInfo(
    Element* element,
    const InspectorImcbHighlightConfig& config,
    float scale) {
  if (!element) {
    return nullptr;
  }
  LayoutBox* box = element->GetLayoutBox();
  if (!box || !box->IsOutOfFlowPositioned()) {
    return nullptr;
  }

  LocalFrameView* containing_view = element->GetDocument().View();
  if (!containing_view) {
    return nullptr;
  }

  LayoutBox* container = box->ContainingBox();
  if (!container) {
    return nullptr;
  }

  const std::optional<PhysicalRect> imcb_rect =
      box->InsetModifiedContainingBlockRect();
  if (!imcb_rect) {
    return nullptr;
  }

  std::unique_ptr<protocol::DictionaryValue> imcb_info =
      protocol::DictionaryValue::create();

  // 1. Inset-Modified Containing Block (IMCB) border.
  gfx::QuadF imcb_quad = container->LocalRectToAbsoluteQuad(*imcb_rect);
  FrameQuadToViewport(containing_view, imcb_quad);
  HighlightPathBuilder imcb_builder;
  imcb_builder.AppendPath(QuadToPath(imcb_quad), scale);
  imcb_info->setValue("imcbBorder", imcb_builder.Release());

  // 2. Containing Block border.
  PhysicalRect cb_rect = container->PhysicalPaddingBoxRect();
  gfx::QuadF cb_quad = container->LocalRectToAbsoluteQuad(cb_rect);
  FrameQuadToViewport(containing_view, cb_quad);
  HighlightPathBuilder cb_builder;
  cb_builder.AppendPath(QuadToPath(cb_quad), scale);
  imcb_info->setValue("containingBlockBorder", cb_builder.Release());

  // 3. Referenced target anchor element(s) and 4. Position-area grid
  // (only when element is anchor positioned).
  bool is_anchor_positioned = box->Style().GetDefaultAnchorData().GetType() !=
                                  StylePositionAnchor::Type::kNone ||
                              !box->Style().GetPositionArea().IsNone() ||
                              box->Style().HasAnchorFunctions() ||
                              box->AcceptableImplicitAnchor();

  gfx::QuadF target_quad;
  gfx::QuadF target_abs_quad;
  bool has_target_quad = false;
  if (is_anchor_positioned) {
    const LayoutObject* target = box->FindDefaultAnchor();
    String anchor_name;
    if (target) {
      const DefaultAnchorData default_anchor =
          box->Style().GetDefaultAnchorData();
      if (default_anchor.GetType() == StylePositionAnchor::Type::kName) {
        anchor_name = default_anchor.GetName().GetName().GetString();
      }
      if (anchor_name.empty()) {
        if (target->Style().AnchorName() &&
            !target->Style().AnchorName()->GetNames().empty()) {
          anchor_name = target->Style()
                            .AnchorName()
                            ->GetNames()
                            .front()
                            ->GetName()
                            .GetString();
        } else if (const auto* target_elem =
                       DynamicTo<Element>(target->GetNode())) {
          if (target_elem->HasID()) {
            anchor_name = "#" + target_elem->GetIdAttribute();
          } else {
            anchor_name = target_elem->nodeName().DeprecatedLower();
          }
        }
      }

      if (const auto* target_box = DynamicTo<LayoutBox>(target)) {
        target_quad = target_box->LocalRectToAbsoluteQuad(
            target_box->PhysicalBorderBoxRect());
        has_target_quad = true;
      } else {
        Vector<gfx::QuadF> quads;
        target->AbsoluteQuads(quads);
        if (!quads.empty()) {
          target_quad = quads[0];
          has_target_quad = true;
        }
      }

      if (has_target_quad) {
        target_abs_quad = target_quad;
        FrameQuadToViewport(containing_view, target_quad);
        HighlightPathBuilder target_builder;
        target_builder.AppendPath(QuadToPath(target_quad), scale);

        auto target_info = protocol::DictionaryValue::create();
        target_info->setValue("anchorBorder", target_builder.Release());
        if (!anchor_name.empty()) {
          target_info->setString("name", anchor_name);
        }

        auto anchor_targets = protocol::ListValue::create();
        anchor_targets->pushValue(std::move(target_info));
        imcb_info->setArray("anchorTargets", std::move(anchor_targets));
      }
    }

    // 4. 9-Cell position-area grid.
    if (config.show_position_area_grid &&
        !box->Style().GetPositionArea().IsNone() && has_target_quad) {
      auto position_area_grid = protocol::DictionaryValue::create();

      // Grid border is the containing block bounds.
      HighlightPathBuilder grid_border_builder;
      grid_border_builder.AppendPath(QuadToPath(cb_quad), scale);
      position_area_grid->setValue("gridBorder", grid_border_builder.Release());

      // Project the anchor element's bounds into the containing block's local
      // coordinate space so the grid lines align with the container even under
      // CSS transforms.
      gfx::QuadF target_local_quad =
          container->AbsoluteToLocalQuad(target_abs_quad);
      gfx::RectF target_local_box = target_local_quad.BoundingBox();

      auto grid_lines = protocol::ListValue::create();
      auto build_line = [&](gfx::PointF p1_local, gfx::PointF p2_local) {
        gfx::PointF p1_viewport = FramePointToViewport(
            containing_view, container->LocalToAbsolutePoint(p1_local));
        gfx::PointF p2_viewport = FramePointToViewport(
            containing_view, container->LocalToAbsolutePoint(p2_local));
        PathBuilder line_builder;
        line_builder.MoveTo(p1_viewport);
        line_builder.LineTo(p2_viewport);
        HighlightPathBuilder builder;
        builder.AppendPath(line_builder.Finalize(), scale);
        return builder.Release();
      };

      float cb_left = cb_rect.X().ToFloat();
      float cb_right = cb_rect.Right().ToFloat();
      float cb_top = cb_rect.Y().ToFloat();
      float cb_bottom = cb_rect.Bottom().ToFloat();

      // 2 vertical lines extending anchor's left and right physical edges
      // across CB in container coordinates.
      grid_lines->pushValue(
          build_line(gfx::PointF(target_local_box.x(), cb_top),
                     gfx::PointF(target_local_box.x(), cb_bottom)));
      grid_lines->pushValue(
          build_line(gfx::PointF(target_local_box.right(), cb_top),
                     gfx::PointF(target_local_box.right(), cb_bottom)));

      // 2 horizontal lines extending anchor's top and bottom physical edges
      // across CB in container coordinates.
      grid_lines->pushValue(
          build_line(gfx::PointF(cb_left, target_local_box.y()),
                     gfx::PointF(cb_right, target_local_box.y())));
      grid_lines->pushValue(
          build_line(gfx::PointF(cb_left, target_local_box.bottom()),
                     gfx::PointF(cb_right, target_local_box.bottom())));

      position_area_grid->setArray("gridLines", std::move(grid_lines));

      // Active region calculation.
      if (const auto& offsets = box->Style().PositionAreaOffsets()) {
        PhysicalRect active_rect = cb_rect;
        active_rect.Contract(offsets->insets);
        gfx::QuadF active_quad =
            container->LocalRectToAbsoluteQuad(active_rect);
        FrameQuadToViewport(containing_view, active_quad);
        HighlightPathBuilder active_builder;
        active_builder.AppendPath(QuadToPath(active_quad), scale);
        position_area_grid->setValue("activeRegion", active_builder.Release());
      }

      imcb_info->setValue("positionAreaGrid", std::move(position_area_grid));
    }
  }

  // 5. Config info.
  imcb_info->setValue("imcbHighlightConfig",
                      BuildImcbHighlightConfigInfo(config));

  return imcb_info;
}

// static
InspectorHighlightConfig InspectorHighlight::DefaultConfig() {
  InspectorHighlightConfig config;
  config.content = Color(255, 0, 0, 0);
  config.content_outline = Color(128, 0, 0, 0);
  config.padding = Color(0, 255, 0, 0);
  config.border = Color(0, 0, 255, 0);
  config.margin = Color(255, 255, 255, 0);
  config.event_target = Color(128, 128, 128, 0);
  config.shape = Color(0, 0, 0, 0);
  config.shape_margin = Color(128, 128, 128, 0);
  config.show_info = true;
  config.show_styles = false;
  config.show_rulers = true;
  config.show_extension_lines = true;
  config.css_grid = Color::kTransparent;
  config.color_format = ColorFormat::kHex;
  config.grid_highlight_config = std::make_unique<InspectorGridHighlightConfig>(
      InspectorHighlight::DefaultGridConfig());
  config.flex_container_highlight_config =
      std::make_unique<InspectorFlexContainerHighlightConfig>(
          InspectorHighlight::DefaultFlexContainerConfig());
  config.flex_item_highlight_config =
      std::make_unique<InspectorFlexItemHighlightConfig>(
          InspectorHighlight::DefaultFlexItemConfig());
  return config;
}

// static
InspectorGridHighlightConfig InspectorHighlight::DefaultGridConfig() {
  InspectorGridHighlightConfig config;
  config.grid_color = Color(255, 0, 0, 0);
  config.row_line_color = Color(128, 0, 0, 0);
  config.column_line_color = Color(128, 0, 0, 0);
  config.row_gap_color = Color(0, 255, 0, 0);
  config.column_gap_color = Color(0, 0, 255, 0);
  config.row_hatch_color = Color(255, 255, 255, 0);
  config.column_hatch_color = Color(128, 128, 128, 0);
  config.area_border_color = Color(255, 0, 0, 0);
  config.grid_background_color = Color(255, 0, 0, 0);
  config.show_grid_extension_lines = true;
  config.show_positive_line_numbers = true;
  config.show_negative_line_numbers = true;
  config.show_area_names = true;
  config.show_line_names = true;
  config.grid_border_dash = false;
  config.row_line_dash = true;
  config.column_line_dash = true;
  config.show_track_sizes = true;
  return config;
}

// static
InspectorFlexContainerHighlightConfig
InspectorHighlight::DefaultFlexContainerConfig() {
  InspectorFlexContainerHighlightConfig config;
  config.container_border =
      std::optional<LineStyle>(InspectorHighlight::DefaultLineStyle());
  config.line_separator =
      std::optional<LineStyle>(InspectorHighlight::DefaultLineStyle());
  config.item_separator =
      std::optional<LineStyle>(InspectorHighlight::DefaultLineStyle());
  config.main_distributed_space =
      std::optional<BoxStyle>(InspectorHighlight::DefaultBoxStyle());
  config.cross_distributed_space =
      std::optional<BoxStyle>(InspectorHighlight::DefaultBoxStyle());
  config.row_gap_space =
      std::optional<BoxStyle>(InspectorHighlight::DefaultBoxStyle());
  config.column_gap_space =
      std::optional<BoxStyle>(InspectorHighlight::DefaultBoxStyle());
  config.cross_alignment =
      std::optional<LineStyle>(InspectorHighlight::DefaultLineStyle());
  return config;
}

// static
InspectorFlexItemHighlightConfig InspectorHighlight::DefaultFlexItemConfig() {
  InspectorFlexItemHighlightConfig config;
  config.base_size_box =
      std::optional<BoxStyle>(InspectorHighlight::DefaultBoxStyle());
  config.base_size_border =
      std::optional<LineStyle>(InspectorHighlight::DefaultLineStyle());
  config.flexibility_arrow =
      std::optional<LineStyle>(InspectorHighlight::DefaultLineStyle());
  return config;
}

// static
LineStyle InspectorHighlight::DefaultLineStyle() {
  LineStyle style;
  style.color = Color(255, 0, 0, 0);
  style.pattern = "solid";
  return style;
}

// static
BoxStyle InspectorHighlight::DefaultBoxStyle() {
  BoxStyle style;
  style.fill_color = Color(255, 0, 0, 0);
  style.hatch_color = Color(255, 0, 0, 0);
  return style;
}

}  // namespace blink
