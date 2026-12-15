/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2009, 2010, 2011 Apple Inc. All
 * rights reserved.
 * Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2009 Torch Mobile Inc. All rights reserved.
 * (http://www.torchmobile.com/)
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

#include "third_party/blink/renderer/core/dom/node.h"

#include <algorithm>
#include <ranges>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/no_destructor.h"
#include "third_party/blink/public/mojom/input/focus_type.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_get_root_node_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_node_string_trustedscript.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_string_trustedscript.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/ad_tracker/script_initiation_monitor.h"
#include "third_party/blink/renderer/core/animation/scroll_timeline.h"
#include "third_party/blink/renderer/core/css/css_selector.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_context.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_document_state.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"
#include "third_party/blink/renderer/core/dom/attr.h"
#include "third_party/blink/renderer/core/dom/attribute.h"
#include "third_party/blink/renderer/core/dom/child_frame_disconnector.h"
#include "third_party/blink/renderer/core/dom/child_list_mutation_scope.h"
#include "third_party/blink/renderer/core/dom/child_node_list.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_fragment.h"
#include "third_party/blink/renderer/core/dom/document_type.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/events/event_dispatch_forbidden_scope.h"
#include "third_party/blink/renderer/core/dom/events/event_dispatcher.h"
#include "third_party/blink/renderer/core/dom/events/event_listener.h"
#include "third_party/blink/renderer/core/dom/events/event_path.h"
#include "third_party/blink/renderer/core/dom/flat_tree_node_data.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/dom/focus_params.h"
#include "third_party/blink/renderer/core/dom/layout_tree_builder_traversal.h"
#include "third_party/blink/renderer/core/dom/mutation_observer_registration.h"
#include "third_party/blink/renderer/core/dom/node-inl.h"
#include "third_party/blink/renderer/core/dom/node_cloning_data.h"
#include "third_party/blink/renderer/core/dom/node_lists_node_data.h"
#include "third_party/blink/renderer/core/dom/node_rare_data.h"
#include "third_party/blink/renderer/core/dom/node_traversal.h"
#include "third_party/blink/renderer/core/dom/processing_instruction.h"
#include "third_party/blink/renderer/core/dom/range.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/slot_assignment.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_engine.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_forbidden_scope.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_in_progress_scope.h"
#include "third_party/blink/renderer/core/dom/static_node_list.h"
#include "third_party/blink/renderer/core/dom/template_content_document_fragment.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/dom/text_visitor.h"
#include "third_party/blink/renderer/core/dom/tree_scope_adopter.h"
#include "third_party/blink/renderer/core/dom/user_action_element_set.h"
#include "third_party/blink/renderer/core/dom/user_action_element_traversal.h"
#include "third_party/blink/renderer/core/editing/editing_behavior.h"
#include "third_party/blink/renderer/core/editing/editing_utilities.h"
#include "third_party/blink/renderer/core/editing/editor.h"
#include "third_party/blink/renderer/core/editing/markers/document_marker_controller.h"
#include "third_party/blink/renderer/core/editing/serializers/serialization.h"
#include "third_party/blink/renderer/core/event_target_names.h"
#include "third_party/blink/renderer/core/events/event_util.h"
#include "third_party/blink/renderer/core/events/gesture_event.h"
#include "third_party/blink/renderer/core/events/input_event.h"
#include "third_party/blink/renderer/core/events/keyboard_event.h"
#include "third_party/blink/renderer/core/events/mouse_event.h"
#include "third_party/blink/renderer/core/events/pointer_event.h"
#include "third_party/blink/renderer/core/events/pointer_event_factory.h"
#include "third_party/blink/renderer/core/events/text_event.h"
#include "third_party/blink/renderer/core/events/touch_event.h"
#include "third_party/blink/renderer/core/events/ui_event.h"
#include "third_party/blink/renderer/core/events/wheel_event.h"
#include "third_party/blink/renderer/core/exported/web_plugin_container_impl.h"
#include "third_party/blink/renderer/core/frame/event_handler_registry.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_client.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/fullscreen/fullscreen.h"
#include "third_party/blink/renderer/core/html/custom/custom_element.h"
#include "third_party/blink/renderer/core/html/forms/form_control_disabled_state.h"
#include "third_party/blink/renderer/core/html/forms/html_form_control_element.h"
#include "third_party/blink/renderer/core/html/forms/html_form_element.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/forms/text_control_element.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/html/html_dialog_element.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_embed_element.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/html/html_object_element.h"
#include "third_party/blink/renderer/core/html/html_script_element.h"
#include "third_party/blink/renderer/core/html/html_slot_element.h"
#include "third_party/blink/renderer/core/html/html_stream.h"
#include "third_party/blink/renderer/core/html/html_template_element.h"
#include "third_party/blink/renderer/core/html/parser/fragment_parser.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/input/event_handler.h"
#include "third_party/blink/renderer/core/input/input_device_capabilities.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/inspector/inspector_trace_events.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_embedded_content.h"
#include "third_party/blink/renderer/core/layout/layout_shift_tracker.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/mathml_names.h"
#include "third_party/blink/renderer/core/page/context_menu_controller.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/scrolling/top_document_root_scroller_controller.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/svg/graphics/svg_image.h"
#include "third_party/blink/renderer/core/svg/svg_element.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_script.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_types_names.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_types_util.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_pseudo_element_base.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_supplement.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_utils.h"
#include "third_party/blink/renderer/core/xml_names.h"
#include "third_party/blink/renderer/core/xmlns_names.h"
#include "third_party/blink/renderer/platform/bindings/dom_data_store.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/bindings/v8_dom_wrapper.h"
#include "third_party/blink/renderer/platform/graphics/dom_node_id.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/instrumentation/instance_counters.h"
#include "third_party/blink/renderer/platform/instrumentation/tracing/trace_event.h"
#include "third_party/blink/renderer/platform/instrumentation/tracing/traced_value.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/allocator/partitions.h"
#include "third_party/blink/renderer/platform/wtf/hash_set.h"
#include "third_party/blink/renderer/platform/wtf/size_assertions.h"
#include "third_party/blink/renderer/platform/wtf/text/character_visitor.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/blink/renderer/platform/wtf/wtf.h"

#if DUMP_NODE_STATISTICS
#include "third_party/blink/renderer/core/dom/named_node_map.h"
#endif

namespace blink {

namespace {

ScriptInitiationMonitor* GetScriptInitiationMonitorForInsertion(
    const Node& node) {
  LocalFrame* frame = node.GetDocument().GetFrame();
  return frame ? frame->GetScriptInitiationMonitor() : nullptr;
}

}  // namespace

using ReattachHookScope = LayoutShiftTracker::ReattachHookScope;

// We want to keep Node small.  This struct + assert calls our attention to a
// change that might be undesirable, so that we make sure to consider whether
// it's worthwhile. EventTarget's member is listed here too, so that growing
// EventTarget is also caught.
struct SameSizeAsNode : ScriptWrappable {
  Member<void*> event_target_data;
  uint32_t node_flags_;
  subtle::UncompressedMember<int> uncompressed[2];
  Member<void*> members[4];
};

ASSERT_SIZE(Node, SameSizeAsNode);

// Right now we have the member variables of Node ordered so as to
// reduce padding.  If the object layout of its base class changes, this
// ordering might stop being optimal.  This struct + assert are intended
// to catch if that happens, so that we can reorder the members again.
struct NotSmallerThanNode : EventTarget {
  subtle::UncompressedMember<int> uncompressed[2];
  Member<void*> members[4];
  uint32_t node_flags_;
};

static_assert(sizeof(Node) <= sizeof(NotSmallerThanNode),
              "members of node should be reordered for better packing");

#if DUMP_NODE_STATISTICS
using WeakNodeSet = GCedHeapHashSet<WeakMember<Node>>;
static WeakNodeSet& LiveNodeSet() {
  DCHECK(IsMainThread());
  static base::NoDestructor<Persistent<WeakNodeSet>> set(
      MakeGarbageCollected<WeakNodeSet>());
  return **set;
}

void Node::DumpStatistics() {
  size_t nodes_with_rare_data = 0;

  size_t element_nodes = 0;
  size_t attr_nodes = 0;
  size_t text_nodes = 0;
  size_t cdata_nodes = 0;
  size_t comment_nodes = 0;
  size_t pi_nodes = 0;
  size_t document_nodes = 0;
  size_t doc_type_nodes = 0;
  size_t fragment_nodes = 0;
  size_t shadow_root_nodes = 0;

  HashMap<String, size_t> per_tag_count;

  size_t attributes = 0;
  size_t elements_with_attribute_storage = 0;
  size_t elements_with_rare_data = 0;
  size_t elements_with_named_node_map = 0;

  {
    ScriptForbiddenScope forbid_script_during_raw_iteration;
    for (Node* node : LiveNodeSet()) {
      if (node->data_) {
        ++nodes_with_rare_data;
        if (auto* element = DynamicTo<Element>(node)) {
          ++elements_with_rare_data;
          if (element->HasNamedNodeMap()) {
            ++elements_with_named_node_map;
          }
        }
      }

      switch (node->getNodeType()) {
        case kElementNode: {
          ++element_nodes;

          // Tag stats
          auto* element = To<Element>(node);
          auto result = per_tag_count.insert(element->tagName(), 1);
          if (!result.is_new_entry) {
            result.stored_value->value++;
          }

          size_t attributeCount = element->AttributesWithoutUpdate().size();
          if (attributeCount) {
            attributes += attributeCount;
            ++elements_with_attribute_storage;
          }
          break;
        }
        case kAttributeNode: {
          ++attr_nodes;
          break;
        }
        case kTextNode: {
          ++text_nodes;
          break;
        }
        case kCdataSectionNode: {
          ++cdata_nodes;
          break;
        }
        case kCommentNode: {
          ++comment_nodes;
          break;
        }
        case kProcessingInstructionNode: {
          ++pi_nodes;
          break;
        }
        case kDocumentNode: {
          ++document_nodes;
          break;
        }
        case kDocumentTypeNode: {
          ++doc_type_nodes;
          break;
        }
        case kDocumentFragmentNode: {
          if (node->IsShadowRoot()) {
            ++shadow_root_nodes;
          } else {
            ++fragment_nodes;
          }
          break;
        }
      }
    }
  }

  std::stringstream per_tag_stream;
  for (const auto& entry : per_tag_count) {
    per_tag_stream << "  Number of <" << entry.key.Utf8().data()
                   << "> tags: " << entry.value << "\n";
  }

  LOG(INFO) << "\n"
            << "Number of Nodes: " << LiveNodeSet().size() << "\n"
            << "Number of Nodes with RareData: " << nodes_with_rare_data
            << "\n\n"

            << "NodeType distribution:\n"
            << "  Number of Element nodes: " << element_nodes << "\n"
            << "  Number of Attribute nodes: " << attr_nodes << "\n"
            << "  Number of Text nodes: " << text_nodes << "\n"
            << "  Number of CDATASection nodes: " << cdata_nodes << "\n"
            << "  Number of Comment nodes: " << comment_nodes << "\n"
            << "  Number of ProcessingInstruction nodes: " << pi_nodes << "\n"
            << "  Number of Document nodes: " << document_nodes << "\n"
            << "  Number of DocumentType nodes: " << doc_type_nodes << "\n"
            << "  Number of DocumentFragment nodes: " << fragment_nodes << "\n"
            << "  Number of ShadowRoot nodes: " << shadow_root_nodes << "\n"

            << "Element tag name distribution:\n"
            << per_tag_stream.str()

            << "Attributes:\n"
            << "  Number of Attributes (non-Node and Node): " << attributes
            << " x " << sizeof(Attribute) << "Bytes\n"
            << "  Number of Elements with attribute storage: "
            << elements_with_attribute_storage << " x " << sizeof(ElementData)
            << "Bytes\n"
            << "  Number of Elements with RareData: " << elements_with_rare_data
            << " x " << sizeof(NodeRareData) << "Bytes\n"
            << "  Number of Elements with NamedNodeMap: "
            << elements_with_named_node_map << " x " << sizeof(NamedNodeMap)
            << "Bytes";
}
#endif

Node::Node(TreeScope* tree_scope, ConstructionType type)
    : node_flags_(type),
      tree_scope_(tree_scope),
      parent_or_shadow_host_node_(kParentNodeTag, nullptr),
      previous_(nullptr),
      next_(nullptr),
      layout_object_(nullptr),
      data_(nullptr) {
  DCHECK(tree_scope_ || type == kCreateDocument || type == kCreateShadowRoot);
#if DUMP_NODE_STATISTICS
  LiveNodeSet().insert(this);
#endif
  InstanceCounters::IncrementCounter(InstanceCounters::kNodeCounter);
  // Document is required for probe sink.
  if (tree_scope_) {
    probe::NodeCreated(this);
  }
}

Node::~Node() {
  InstanceCounters::DecrementCounter(InstanceCounters::kNodeCounter);
}

DOMNodeId Node::GetDomNodeId() {
  return DOMNodeIds::IdForNode(this);
}

// static
Node* Node::FromDomNodeId(DOMNodeId dom_node_id) {
  return DOMNodeIds::NodeForId(dom_node_id);
}

NodeRareData& Node::CreateRareData() {
  data_ = NodeRareData::Create();
  return *data_;
}

void Node::MaybeAddNodeInsertedTraceEvent() {
  DEVTOOLS_TIMELINE_TRACE_EVENT_INSTANT_WITH_CATEGORIES(
      TRACE_DISABLED_BY_DEFAULT("devtools.timeline.invalidationTracking"),
      "StyleRecalcInvalidationTracking",
      inspector_style_recalc_invalidation_tracking_event::Data, this,
      kLocalStyleChange,
      StyleChangeReasonForTracing::Create(style_change_reason::kNodeInserted));
}

Node* Node::ToNode() {
  return this;
}

String Node::nodeValue() const {
  return String();
}

void Node::setNodeValue(const String&, ExceptionState&) {
  // By default, setting nodeValue has no effect.
}

NodeList* Node::childNodes() {
  auto* this_node = DynamicTo<ContainerNode>(this);
  auto& node_lists =
      EnsureRareData().EnsureNodeLists().RefreshNodeAndUnwrap(*this);
  if (this_node) {
    return node_lists.EnsureChildNodeList(*this_node);
  }
  return node_lists.EnsureEmptyChildNodeList(*this);
}

// TODO(crbug.com/447642032): Implement previous / next sibling for overscroll
// pseudo-elements.
Node* Node::PseudoAwarePreviousSibling() const {
  Element* parent = parentElement();
  if (!parent || HasPreviousSibling()) {
    return previousSibling();
  }

  PseudoId pseudo_id = GetPseudoId();

  if (pseudo_id == kPseudoIdColumn) {
    // kPseudoIdColumn is an array of indexed pseudo-elements.  If this node
    // is one of them (and not the first), find the previous one in the array.
    auto* column = To<ColumnPseudoElement>(this);
    if (column->Index() > 0) {
      return parent->GetColumnPseudoElements()->at(column->Index() - 1u);
    }
  }

  auto pseudo_iter = std::ranges::find(kElementChildPseudoOrder, pseudo_id);
  if (pseudo_iter != kElementChildPseudoOrder.end()) {
    while (pseudo_iter != kElementChildPseudoOrder.begin()) {
      --pseudo_iter;
      switch (*pseudo_iter) {
        case kPseudoIdColumn:
          // kPseudoIdColumn is an array of indexed pseudo-elements.  If this
          // node is after it and the array is present, return its last item.
          if (const ColumnPseudoElementsVector* columns =
                  parent->GetColumnPseudoElements();
              columns && !columns->empty()) {
            return columns->back();
          }
          break;
        case kPseudoIdNone:
          if (Node* previous = parent->lastChild()) {
            return previous;
          }
          break;
        default:
          if (Node* previous = parent->GetPseudoElement(*pseudo_iter)) {
            return previous;
          }
          break;
      }
    }
    return nullptr;
  }

  switch (pseudo_id) {
    // The pseudos of the view transition subtree have a known structure and
    // cannot create other pseudos so these are handled separately of the above
    // cases. For details on view-transition pseudo ordering, see
    // https://chromium.googlesource.com/chromium/src/+/main/third_party/blink/renderer/core/view_transition/README.md#pseudo-element-traversal
    case kPseudoIdViewTransitionNew:
      CHECK_EQ(parent->GetPseudoId(), kPseudoIdViewTransitionImagePair);
      return parent->GetPseudoElement(
          kPseudoIdViewTransitionOld,
          To<ViewTransitionPseudoElementBase>(this)->view_transition_name());
    case kPseudoIdViewTransitionGroup: {
      auto* pseudo = To<ViewTransitionPseudoElementBase>(this);
      auto* parent_pseudo = To<ViewTransitionPseudoElementBase>(parent);
      const Vector<AtomicString>& names =
          parent_pseudo->GetContainedViewTransitionNames();
      wtf_size_t found_index = names.Find(pseudo->view_transition_name());
      CHECK_NE(found_index, kNotFound);
      if (found_index == 0) {
        return nullptr;
      }
      return parent->GetPseudoElement(kPseudoIdViewTransitionGroup,
                                      names[found_index - 1]);
    }
    case kPseudoIdViewTransitionGroupChildren:
      CHECK_EQ(parent->GetPseudoId(), kPseudoIdViewTransitionGroup);
      return parent->GetPseudoElement(
          kPseudoIdViewTransitionImagePair,
          To<ViewTransitionPseudoElementBase>(this)->view_transition_name());
    case kPseudoIdViewTransitionImagePair:
    case kPseudoIdViewTransitionOld:
      return nullptr;
    default:
      NOTREACHED();
  }
}

Node* Node::PseudoAwareNextSibling() const {
  Element* parent = parentElement();
  if (!parent || HasNextSibling()) {
    return nextSibling();
  }

  PseudoId pseudo_id = GetPseudoId();

  if (pseudo_id == kPseudoIdColumn) {
    // kPseudoIdColumn is an array of indexed pseudo-elements.  If this node
    // is one of them (and not the last), find the next one in the array.
    auto* column = To<ColumnPseudoElement>(this);
    const ColumnPseudoElementsVector* columns =
        parent->GetColumnPseudoElements();
    if (column->Index() + 1u < columns->size()) {
      return columns->at(column->Index() + 1u);
    }
  }
  auto pseudo_iter = std::ranges::find(kElementChildPseudoOrder, pseudo_id);
  if (pseudo_iter != kElementChildPseudoOrder.end()) {
    while (++pseudo_iter != kElementChildPseudoOrder.end()) {
      switch (*pseudo_iter) {
        case kPseudoIdColumn:
          // kPseudoIdColumn is an array of indexed pseudo-elements.  If this
          // node is before it and the array is present, return its first
          // item.
          if (const ColumnPseudoElementsVector* columns =
                  parent->GetColumnPseudoElements();
              columns && !columns->empty()) {
            return columns->front();
          }
          break;
        case kPseudoIdNone:
          if (parent->HasChildren()) {
            return parent->firstChild();
          }
          break;
        default:
          if (Node* next = parent->GetPseudoElement(*pseudo_iter)) {
            return next;
          }
          break;
      }
    }
    return nullptr;
  }

  switch (pseudo_id) {
    case kPseudoIdViewTransitionOld:
      CHECK_EQ(parent->GetPseudoId(), kPseudoIdViewTransitionImagePair);
      return parent->GetPseudoElement(
          kPseudoIdViewTransitionNew,
          To<ViewTransitionPseudoElementBase>(this)->view_transition_name());
    case kPseudoIdViewTransitionGroup: {
      auto* pseudo = To<ViewTransitionPseudoElementBase>(this);
      auto* parent_pseudo = To<ViewTransitionPseudoElementBase>(parent);
      const Vector<AtomicString>& names =
          parent_pseudo->GetContainedViewTransitionNames();
      wtf_size_t found_index = names.Find(pseudo->view_transition_name());
      CHECK_NE(found_index, kNotFound);
      if (found_index == names.size() - 1) {
        return nullptr;
      }
      return parent->GetPseudoElement(kPseudoIdViewTransitionGroup,
                                      names[found_index + 1]);
    }
    case kPseudoIdViewTransitionImagePair:
      CHECK_EQ(parent->GetPseudoId(), kPseudoIdViewTransitionGroup);
      return parent->GetPseudoElement(
          kPseudoIdViewTransitionGroupChildren,
          To<ViewTransitionPseudoElementBase>(this)->view_transition_name());
    case kPseudoIdViewTransitionGroupChildren:
    case kPseudoIdViewTransitionNew:
      return nullptr;
    default:
      NOTREACHED();
  }
}

Node* Node::PseudoAwareFirstChild() const {
  if (const auto* current_element = DynamicTo<Element>(this)) {
    // See comments in PseudoAwarePreviousSibling for details on view-transition
    // pseudo traversal.
    if (GetPseudoId() == kPseudoIdViewTransition) {
      const Vector<AtomicString>& names =
          To<ViewTransitionPseudoElementBase>(this)->GetViewTransitionNames();
      if (names.empty()) {
        return nullptr;
      }
      return current_element->GetPseudoElement(kPseudoIdViewTransitionGroup,
                                               names.front());
    }
    if (GetPseudoId() == kPseudoIdViewTransitionGroup) {
      return current_element->GetPseudoElement(
          kPseudoIdViewTransitionImagePair,
          To<ViewTransitionPseudoElementBase>(this)->view_transition_name());
    }
    if (GetPseudoId() == kPseudoIdViewTransitionImagePair) {
      const AtomicString& name =
          To<ViewTransitionPseudoElementBase>(this)->view_transition_name();
      if (Node* first = current_element->GetPseudoElement(
              kPseudoIdViewTransitionOld, name)) {
        return first;
      }

      return current_element->GetPseudoElement(kPseudoIdViewTransitionNew,
                                               name);
    }
    if (GetPseudoId() == kPseudoIdViewTransitionGroupChildren) {
      const Vector<AtomicString>& nested_names =
          To<ViewTransitionPseudoElementBase>(current_element)
              ->GetContainedViewTransitionNames();
      CHECK(!nested_names.empty());
      return current_element->GetPseudoElement(kPseudoIdViewTransitionGroup,
                                               nested_names.front());
    }

    for (PseudoId pseudo_id : kElementChildPseudoOrder) {
      switch (pseudo_id) {
        case kPseudoIdColumn:
          // kPseudoIdColumn is an array of indexed pseudo-elements.  Return
          // its first item if the array is present.
          if (const ColumnPseudoElementsVector* columns =
                  current_element->GetColumnPseudoElements();
              columns && !columns->empty()) {
            if (Node* first = columns->front()) {
              return first;
            }
          }
          break;
        case kPseudoIdNone:
          if (Node* first = current_element->firstChild()) {
            return first;
          }
          break;
        default:
          if (Node* first = current_element->GetPseudoElement(pseudo_id)) {
            return first;
          }
          break;
      }
    }
    return nullptr;
  }

  return firstChild();
}

Node* Node::PseudoAwareLastChild() const {
  if (const auto* current_element = DynamicTo<Element>(this)) {
    // See comments in PseudoAwarePreviousSibling for details on view-transition
    // pseudo traversal.
    if (GetPseudoId() == kPseudoIdViewTransition) {
      const Vector<AtomicString>& names =
          To<ViewTransitionPseudoElementBase>(this)
              ->GetContainedViewTransitionNames();
      if (names.empty()) {
        return nullptr;
      }
      return current_element->GetPseudoElement(kPseudoIdViewTransitionGroup,
                                               names.back());
    }
    if (GetPseudoId() == kPseudoIdViewTransitionGroup) {
      if (!To<ViewTransitionPseudoElementBase>(current_element)
               ->GetContainedViewTransitionNames()
               .empty()) {
        return current_element->GetPseudoElement(
            kPseudoIdViewTransitionGroupChildren,
            To<ViewTransitionPseudoElementBase>(this)->view_transition_name());
      } else {
        return current_element->GetPseudoElement(
            kPseudoIdViewTransitionImagePair,
            To<ViewTransitionPseudoElementBase>(this)->view_transition_name());
      }
    }
    if (GetPseudoId() == kPseudoIdViewTransitionImagePair) {
      const AtomicString& name =
          To<ViewTransitionPseudoElementBase>(this)->view_transition_name();
      if (Node* last = current_element->GetPseudoElement(
              kPseudoIdViewTransitionNew, name)) {
        return last;
      }

      return current_element->GetPseudoElement(kPseudoIdViewTransitionOld,
                                               name);
    }

    for (PseudoId pseudo_id : std::views::reverse(kElementChildPseudoOrder)) {
      switch (pseudo_id) {
        case kPseudoIdColumn:
          // kPseudoIdColumn is an array of indexed pseudo-elements.  Return
          // its last item if the array is present.
          if (const ColumnPseudoElementsVector* columns =
                  current_element->GetColumnPseudoElements();
              columns && !columns->empty()) {
            if (Node* last = columns->back()) {
              return last;
            }
          }
          break;
        case kPseudoIdNone:
          if (Node* last = current_element->lastChild()) {
            return last;
          }
          break;
        default:
          if (Node* last = current_element->GetPseudoElement(pseudo_id)) {
            return last;
          }
          break;
      }
    }
    return nullptr;
  }

  return lastChild();
}

Node& Node::TreeRoot() const {
  if (IsInTreeScope()) {
    return GetTreeScope().RootNode();
  }
  const Node* node = this;
  while (node->parentNode()) {
    node = node->parentNode();
  }
  return const_cast<Node&>(*node);
}

Node* Node::getRootNode(const GetRootNodeOptions* options) const {
  return (options->hasComposed() && options->composed())
             ? &ShadowIncludingRoot()
             : &TreeRoot();
}

Node* Node::insertBefore(Node* new_child,
                         Node* ref_child,
                         ExceptionState& exception_state) {
  ScriptInitiationMonitor::ScopedNativeApiExecutionMonitor native_api_scope(
      GetScriptInitiationMonitorForInsertion(*this), kDomInsertionApis);
  auto* this_node = DynamicTo<ContainerNode>(this);
  if (this_node) {
    return this_node->InsertBefore(new_child, ref_child, exception_state);
  }

  exception_state.ThrowDOMException(
      DOMExceptionCode::kHierarchyRequestError,
      "This node type does not support this method.");
  return nullptr;
}

Node* Node::insertBefore(Node* new_child, Node* ref_child) {
  return insertBefore(new_child, ref_child, ASSERT_NO_EXCEPTION);
}

namespace {

bool ValidateMovePreconditions(ContainerNode& parent,
                               Node& new_child,
                               Node* ref_child,
                               ExceptionState& exception_state) {
  // Only perform a state-preserving atomic move if the new parent and the
  // child are ALREADY connected, and its document is the same as `parent`'s.
  // If the child is NOT connected to this document, then script could run
  // during the node's initial post-insertion steps (i.e.,
  // `Node::DidNotifySubtreeInsertionsToDocument()`), and no script is
  // permitted to run during atomic moves.
  const bool perform_state_preserving_atomic_move =
      // "If any of the following conditions are true"
      // " - parent is connected and node is not connected; or"
      // " - parent is not connected and node is connected,"
      // "then..."
      parent.isConnected() == new_child.isConnected() &&
      // "If parent’s shadow-including root is not the same as node’s
      // shadow-including root, then..."
      parent.ShadowIncludingRoot() == new_child.ShadowIncludingRoot() &&
      // "If node is not an Element or a CharacterData node, then ..."
      (new_child.IsElementNode() || new_child.IsCharacterDataNode());
  // These three conditions below are caught by `EnsurePreInsertionValidity()`
  // below:
  //
  // "If parent is not a Document, DocumentFragment, or Element node, then...
  // "If node is a host-including inclusive ancestor of parent, then...
  // "If child is non-null and its parent is not parent, then..."

  // ...throw a "HierarchyRequestError" `DOMException`.
  if (!perform_state_preserving_atomic_move) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kHierarchyRequestError,
        "State-preserving atomic move cannot be performed on nodes "
        "participating in an invalid hierarchy.");
    return false;
  }

  // Validate pre-insertion constraints before entering `ScriptForbiddenScope`,
  // because throwing a `DOMException` constructs a V8 exception object.
  if (!parent.EnsurePreInsertionValidity(
          &new_child, /*new_children=*/nullptr, ref_child,
          /*old_child=*/nullptr, exception_state)) {
    CHECK(exception_state.HadException());
    return false;
  }
  return true;
}

}  // namespace

void Node::moveBefore(Node* new_child,
                      Node* ref_child,
                      ExceptionState& exception_state) {
  DCHECK(new_child);
  CHECK(!GetDocument().StatePreservingAtomicMoveInProgress());

  auto* this_node = DynamicTo<ContainerNode>(this);
  if (!this_node) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kHierarchyRequestError,
        "This node type does not support this method.");
    return;
  }

  if (!ValidateMovePreconditions(*this_node, *new_child, ref_child,
                                 exception_state)) {
    CHECK(exception_state.HadException());
    return;
  }

  // If `this` is inside a `SubframeLoadingDisabler` subtree (for example,
  // `ChildFrameDisconnector` is actively detaching an ancestor and has already
  // collected its frame owners), moving a live frame into `this` would leave a
  // disconnected subtree with a live `ContentFrame()`. Disconnect any
  // subframes in `new_child` before entering `ScriptForbiddenScope` / atomic
  // move, then re-validate in case synchronous handlers mutated the DOM.
  while (new_child->ConnectedSubframeCount() > 0 &&
         SubframeLoadingDisabler::IsSubtreeDisabled(*this)) {
    const unsigned prev_subframe_count = new_child->ConnectedSubframeCount();
    Document* prev_document = &GetDocument();
    const uint64_t prev_dom_version = prev_document->DomTreeVersion();
    ChildFrameDisconnector(
        *new_child, ChildFrameDisconnector::DisconnectReason::kDisconnectSelf)
        .Disconnect();
    if (!ValidateMovePreconditions(*this_node, *new_child, ref_child,
                                   exception_state)) {
      CHECK(exception_state.HadException());
      return;
    }
    // Guard against an overcounted `ConnectedSubframeCount()` causing an
    // infinite loop if `Disconnect()` made no progress and script did not
    // mutate the DOM.
    CHECK(new_child->ConnectedSubframeCount() < prev_subframe_count ||
          &GetDocument() != prev_document ||
          GetDocument().DomTreeVersion() != prev_dom_version);
  }
  CHECK(isConnected() || new_child->ConnectedSubframeCount() == 0);

  // Re-fetch `GetDocument()` after `ChildFrameDisconnector::Disconnect()`,
  // since synchronous event handlers could have adopted both nodes into another
  // document.
  Document& document = GetDocument();
  CHECK(!document.StatePreservingAtomicMoveInProgress());

  if (ref_child == new_child) {
    ref_child = new_child->nextSibling();
  }

  ContainerNode& old_parent = CHECK_DEREF(new_child->parentNode());
  auto* moved_element = DynamicTo<Element>(new_child);
  Element* focused = document.FocusedElement();
  Element* old_focus_within_parent = nullptr;
  if (focused && moved_element &&
      moved_element->IsShadowIncludingInclusiveAncestorOf(*focused)) {
    old_focus_within_parent = UserActionElementTraversal::Next(*moved_element);
  }

  // No script can run synchronously during the move, so nested `moveBefore()`
  // calls (which are only invoked by script) cannot occur. Internal Blink C++
  // hooks (such as UA shadow DOM updates in `RemovedFrom()` / `InsertedInto()`
  // / `ChildrenChanged()`) can still perform nested non-atomic DOM mutations,
  // which are isolated from this move via `SuspendAtomicMoveSubtreeScope`.
  ScriptForbiddenScope forbid_script;
  document.SetStatePreservingAtomicMove(
      *new_child, GetTreeScope() == new_child->GetTreeScope()
                      ? Document::AtomicMoveType::kSameTree
                      : Document::AtomicMoveType::kBetweenTrees);

  this_node->MoveNode(*new_child, ref_child);
  if (moved_element && RuntimeEnabledFeatures::RangeGroupEnabled()) {
    // Keep disabled-state updates inside the atomic move so controls do not
    // synchronously dispatch focus or change events.
    FormControlDisabledState::ReconcileStatePreservingMove(*moved_element,
                                                           old_parent);
  }
  document.ClearStatePreservingAtomicMove();

  new_child->MovedFrom(old_parent);
  if (old_focus_within_parent && old_focus_within_parent->HasFocusWithin()) {
    moved_element->UpdateFocusWithinAfterMove(old_focus_within_parent);
  }
}

Node* Node::replaceChild(Node* new_child,
                         Node* old_child,
                         ExceptionState& exception_state) {
  auto* this_node = DynamicTo<ContainerNode>(this);
  if (this_node) {
    return this_node->ReplaceChild(new_child, old_child, exception_state);
  }

  exception_state.ThrowDOMException(
      DOMExceptionCode::kHierarchyRequestError,
      "This node type does not support this method.");
  return nullptr;
}

Node* Node::replaceChild(Node* new_child, Node* old_child) {
  return replaceChild(new_child, old_child, ASSERT_NO_EXCEPTION);
}

Node* Node::removeChild(Node* old_child, ExceptionState& exception_state) {
  auto* this_node = DynamicTo<ContainerNode>(this);
  if (this_node) {
    return this_node->RemoveChild(old_child, exception_state);
  }

  exception_state.ThrowDOMException(
      DOMExceptionCode::kNotFoundError,
      "This node type does not support this method.");
  return nullptr;
}

Node* Node::removeChild(Node* old_child) {
  return removeChild(old_child, ASSERT_NO_EXCEPTION);
}

Node* Node::appendChild(Node* new_child, ExceptionState& exception_state) {
  ScriptInitiationMonitor::ScopedNativeApiExecutionMonitor native_api_scope(
      GetScriptInitiationMonitorForInsertion(*this), kDomInsertionApis);
  auto* this_node = DynamicTo<ContainerNode>(this);
  if (this_node) {
    return this_node->AppendChild(new_child, exception_state);
  }

  exception_state.ThrowDOMException(
      DOMExceptionCode::kHierarchyRequestError,
      "This node type does not support this method.");
  return nullptr;
}

Node* Node::appendChild(Node* new_child) {
  return appendChild(new_child, ASSERT_NO_EXCEPTION);
}

static bool IsNodeInNodes(
    const Node* const node,
    const HeapVector<Member<V8UnionNodeOrStringOrTrustedScript>>& nodes) {
  for (const V8UnionNodeOrStringOrTrustedScript* node_or_string : nodes) {
    if (node_or_string->IsNode() && node_or_string->GetAsNode() == node) {
      return true;
    }
  }
  return false;
}

static Node* FindViablePreviousSibling(
    const Node& node,
    const HeapVector<Member<V8UnionNodeOrStringOrTrustedScript>>& nodes) {
  for (Node* sibling = node.previousSibling(); sibling;
       sibling = sibling->previousSibling()) {
    if (!IsNodeInNodes(sibling, nodes)) {
      return sibling;
    }
  }
  return nullptr;
}

static Node* FindViableNextSibling(
    const Node& node,
    const HeapVector<Member<V8UnionNodeOrStringOrTrustedScript>>& nodes) {
  for (Node* sibling = node.nextSibling(); sibling;
       sibling = sibling->nextSibling()) {
    if (!IsNodeInNodes(sibling, nodes)) {
      return sibling;
    }
  }
  return nullptr;
}

static Node* NodeOrStringToNode(
    const V8UnionNodeOrStringOrTrustedScript* node_or_string,
    Document& document) {
  // We simply extract the string from whatever constituent type we find.
  switch (node_or_string->GetContentType()) {
    case V8UnionNodeOrStringOrTrustedScript::ContentType::kNode:
      return node_or_string->GetAsNode();
    case V8UnionNodeOrStringOrTrustedScript::ContentType::kString:
      return Text::Create(document, node_or_string->GetAsString());
    case V8UnionNodeOrStringOrTrustedScript::ContentType::kTrustedScript:
      return Text::Create(document,
                          node_or_string->GetAsTrustedScript()->toString());
  }
}

// Converts |node_unions| from bindings into actual Nodes by converting strings
// and script into text nodes via NodeOrStringToNode.
// static
VectorOf<Node> Node::ConvertNodeUnionsIntoNodes(
    const HeapVector<Member<V8UnionNodeOrStringOrTrustedScript>>& node_unions,
    Document& document,
    ExceptionState& exception_state) {
  VectorOf<Node> nodes;
  for (const auto& node_union : node_unions) {
    Node* node = NodeOrStringToNode(node_union, document);
    if (node) {
      if (auto* fragment = DynamicTo<DocumentFragment>(node)) {
        NodeVector fragment_nodes;
        GetChildNodes(*fragment, fragment_nodes);
        fragment->RemoveChildren();
        nodes.append_range(fragment_nodes);
      } else {
        nodes.push_back(node);
      }
    }
  }

  // When there's more than one node, we need to pretend that we're inserting
  // the nodes into a document fragment (which we later insert into the
  // intended parent, which transfers them from the document fragment), but we
  // don't actually do that because of the costs of inserting and later
  // removing (which require walking the entire tree).  Not actually inserting
  // into a DocumentFragment is web observable in some edge cases, and
  // https://github.com/whatwg/dom/issues/1313 proposes to specify this new
  // (faster) behavior instead.
  //
  // TODO(https://github.com/whatwg/dom/issues/1313): We should consider not
  // having different behavior depending on how many nodes are here, which
  // makes it a strange API.
  //
  // The only pre-insertion check that could fail when inserting into a
  // DocumentFragment is the ChildTypeAllowed check.  This will be checked
  // again later when we insert the nodes into their intended parent.
  // However, this does mean we differ from the spec in two ways:
  // * we allow the use of DocumentType nodes (when their eventual parent is a
  //   Document) in these methods where the spec would disallow them.
  // * we perform some of the checks at different times, which means that when
  //   an exception is thrown it could be a different exception from the one
  //   the spec calls for, and we could leave the tree in a different state
  //   than exactly following the spec would lead to.

  if (nodes.size() > 1u) {
    // Remove each node from its parent, and if a node occurs multiple
    // times in the list, remove all except the *last* occurrence.
    HeapHashSet<Member<Node>> nodes_seen;
    HeapVector<Member<Node>> nodes_to_remove;
    for (Node* node : nodes) {
      auto add_result = nodes_seen.insert(node);
      if (add_result.is_new_entry) {
        node->remove(exception_state);
        if (exception_state.HadException()) {
          nodes.clear();
          return nodes;
        }
      } else {
        nodes_to_remove.push_back(node);
      }
    }
    // The same node might be in nodes_to_remove more than once; for
    // each occurrence we will remove one occurrence.  This is slow, but
    // it's handling what is essentially an error case.
    for (Node* node : nodes_to_remove) {
      wtf_size_t index = nodes.Find(node);
      CHECK_NE(index, kNotFound);
      nodes.EraseAt(index);
    }
  }

  return nodes;
}

void Node::prepend(
    const HeapVector<Member<V8UnionNodeOrStringOrTrustedScript>>& nodes,
    ExceptionState& exception_state) {
  auto* this_node = DynamicTo<ContainerNode>(this);
  if (!this_node) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kHierarchyRequestError,
        "This node type does not support this method.");
    return;
  }

  VectorOf<Node> node_vector =
      ConvertNodeUnionsIntoNodes(nodes, GetDocument(), exception_state);
  if (exception_state.HadException()) {
    return;
  }
  this_node->InsertBefore(node_vector, this_node->firstChild(),
                          exception_state);
}

void Node::append(
    const HeapVector<Member<V8UnionNodeOrStringOrTrustedScript>>& nodes,
    ExceptionState& exception_state) {
  ScriptInitiationMonitor::ScopedNativeApiExecutionMonitor native_api_scope(
      GetScriptInitiationMonitorForInsertion(*this), kDomInsertionApis);
  auto* this_node = DynamicTo<ContainerNode>(this);
  if (!this_node) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kHierarchyRequestError,
        "This node type does not support this method.");
    return;
  }

  VectorOf<Node> node_vector =
      ConvertNodeUnionsIntoNodes(nodes, GetDocument(), exception_state);
  if (exception_state.HadException()) {
    return;
  }
  this_node->AppendChildren(node_vector, exception_state);
}

void Node::before(
    const HeapVector<Member<V8UnionNodeOrStringOrTrustedScript>>& nodes,
    ExceptionState& exception_state) {
  ContainerNode* parent = parentNode();
  if (!parent) {
    return;
  }
  Node* viable_previous_sibling = FindViablePreviousSibling(*this, nodes);
  VectorOf<Node> node_vector =
      ConvertNodeUnionsIntoNodes(nodes, GetDocument(), exception_state);
  if (exception_state.HadException()) {
    return;
  }
  parent->InsertBefore(node_vector,
                       viable_previous_sibling
                           ? viable_previous_sibling->nextSibling()
                           : parent->firstChild(),
                       exception_state);
}

void Node::after(
    const HeapVector<Member<V8UnionNodeOrStringOrTrustedScript>>& nodes,
    ExceptionState& exception_state) {
  ContainerNode* parent = parentNode();
  if (!parent) {
    return;
  }
  Node* viable_next_sibling = FindViableNextSibling(*this, nodes);
  VectorOf<Node> node_vector =
      ConvertNodeUnionsIntoNodes(nodes, GetDocument(), exception_state);
  if (exception_state.HadException()) {
    return;
  }
  parent->InsertBefore(node_vector, viable_next_sibling, exception_state);
}

namespace {
ContainerNode* ParentForHTMLInsertion(Node* self,
                                      ExceptionState& exception_state) {
  CHECK(RuntimeEnabledFeatures::NewHTMLSettingMethodsEnabled());
  ContainerNode* parent = self->parentNode();

  if (IsA<HTMLTemplateElement>(parent)) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kHierarchyRequestError,
        "Cannot insert HTML around a direct child of a template element.");
    return nullptr;
  }

  if (!parent || parent->IsElementNode() || parent->IsShadowRoot()) {
    return parent;
  }

  if (parent->IsDocumentFragment() &&
      To<DocumentFragment>(parent)->IsTemplateContent()) {
    return parent->ParentOrShadowHostOrTemplateHostNode();
  }

  exception_state.ThrowDOMException(DOMExceptionCode::kHierarchyRequestError,
                                    "Invalid parent for HTML insertion");
  return nullptr;
}

}  // namespace

void Node::replaceWithHTML(const String& html,
                           SetHTMLOptions* options,
                           ExceptionState& exception_state) {
  if (ContainerNode* parent = ParentForHTMLInsertion(this, exception_state)) {
    parent->ReplaceChildWithHTML(
        this, html,
        FragmentParserConfig::ForContainer(parent, Sanitizer::Mode::kSafe),
        FragmentParserOptions(options), exception_state);
  }
}

void Node::replaceWithHTMLUnsafe(
    const V8UnionStringOrTrustedHTML* html,
    V8UnionSetHTMLUnsafeOptionsOrTrustedHTMLParserOptions* options,
    ExceptionState& exception_state) {
  FragmentParserOptions resolved_options = FragmentParserOptions::From(options);
  String compliant_string = TrustedTypesCheckForFragment(
      html, resolved_options, GetExecutionContext(), trusted_types_names::kNode,
      trusted_types_names::kReplaceWithHTMLUnsafe, exception_state);
  if (exception_state.HadException()) {
    return;
  }

  ContainerNode* parent = ParentForHTMLInsertion(this, exception_state);
  if (!parent) {
    return;
  }
  const FragmentParserConfig config =
      FragmentParserConfig::ForContainer(parent, Sanitizer::Mode::kUnsafe);

  parent->ReplaceChildWithHTML(this, compliant_string, config, resolved_options,
                               exception_state);
}

void Node::beforeHTML(const String& html,
                      SetHTMLOptions* options,
                      ExceptionState& exception_state) {
  ContainerNode* parent = ParentForHTMLInsertion(this, exception_state);
  if (!parent) {
    return;
  }
  parent->InsertHTMLBefore(
      this, html,
      FragmentParserConfig::ForContainer(parent, Sanitizer::Mode::kSafe),
      FragmentParserOptions(options), exception_state);
}

void Node::beforeHTMLUnsafe(
    const V8UnionStringOrTrustedHTML* html,
    V8UnionSetHTMLUnsafeOptionsOrTrustedHTMLParserOptions* options,
    ExceptionState& exception_state) {
  FragmentParserOptions resolved_options = FragmentParserOptions::From(options);
  String compliant_string = TrustedTypesCheckForFragment(
      html, resolved_options, GetExecutionContext(), trusted_types_names::kNode,
      trusted_types_names::kBeforeHTMLUnsafe, exception_state);
  if (exception_state.HadException()) {
    return;
  }

  ContainerNode* parent = ParentForHTMLInsertion(this, exception_state);
  if (!parent) {
    return;
  }
  const FragmentParserConfig config =
      FragmentParserConfig::ForContainer(parent, Sanitizer::Mode::kUnsafe);

  parent->InsertHTMLBefore(this, compliant_string, config, resolved_options,
                           exception_state);
}

void Node::afterHTML(const String& html,
                     SetHTMLOptions* options,
                     ExceptionState& exception_state) {
  ContainerNode* parent = ParentForHTMLInsertion(this, exception_state);
  if (!parent) {
    return;
  }
  parent->InsertHTMLBefore(
      nextSibling(), html,
      FragmentParserConfig::ForContainer(parent, Sanitizer::Mode::kSafe),
      FragmentParserOptions(options), exception_state);
}

void Node::afterHTMLUnsafe(
    const V8UnionStringOrTrustedHTML* html,
    V8UnionSetHTMLUnsafeOptionsOrTrustedHTMLParserOptions* options,
    ExceptionState& exception_state) {
  FragmentParserOptions resolved_options = FragmentParserOptions::From(options);
  String compliant_string = TrustedTypesCheckForFragment(
      html, resolved_options, GetExecutionContext(), trusted_types_names::kNode,
      trusted_types_names::kAfterHTMLUnsafe, exception_state);
  if (exception_state.HadException()) {
    return;
  }

  ContainerNode* parent = ParentForHTMLInsertion(this, exception_state);
  if (!parent) {
    return;
  }
  const FragmentParserConfig config =
      FragmentParserConfig::ForContainer(parent, Sanitizer::Mode::kUnsafe);

  parent->InsertHTMLBefore(nextSibling(), compliant_string, config,
                           resolved_options, exception_state);
}

WritableStream* Node::streamBeforeHTMLUnsafe(
    ScriptState* script_state,
    V8UnionSetHTMLUnsafeOptionsOrTrustedHTMLParserOptions* options,
    ExceptionState& exception_state) {
  std::optional<FragmentParserOptions> resolved_options =
      TrustedTypesCheckForStreaming(
          FragmentParserOptions::From(options), GetExecutionContext(),
          trusted_types_names::kNode,
          trusted_types_names::kStreamBeforeHTMLUnsafe, exception_state);
  if (!resolved_options) {
    return nullptr;
  }
  // Script must never have access to a PseudoElement. Most DOM mutation
  // methods only reach the tree through
  // ContainerNode::EnsurePreInsertionValidity() and related checks, which
  // CHECK against PseudoElements, so they don't need CHECKs of their own. HTML
  // streaming bypasses those checks, because the streaming parser inserts
  // nodes directly. HTMLStream::Create() CHECKs its target and reference node,
  // but the stream{Before,After,ReplaceWith}HTML() methods pass it parentNode()
  // and, for After and ReplaceWith, nextSibling() rather than `this`, so it
  // can't always see a PseudoElement here. A PseudoElement's parentNode() is
  // its originating element, but it isn't in that element's child list, so
  // streaming relative to one would corrupt the tree.
  CHECK(!IsPseudoElement());
  ContainerNode* parent = parentNode();
  if (parent && !parent->CheckValidParentForPartialInsertion(exception_state)) {
    return nullptr;
  }
  return HTMLStream::Create(script_state, parent, this,
                            Sanitizer::Mode::kUnsafe, *resolved_options,
                            exception_state);
}

WritableStream* Node::streamBeforeHTML(ScriptState* script_state,
                                       SetHTMLOptions* options,
                                       ExceptionState& exception_state) {
  // See the comment in streamBeforeHTMLUnsafe().
  CHECK(!IsPseudoElement());
  ContainerNode* parent = parentNode();
  if (parent && !parent->CheckValidParentForPartialInsertion(exception_state)) {
    return nullptr;
  }
  return HTMLStream::Create(script_state, parent, this, Sanitizer::Mode::kSafe,
                            FragmentParserOptions(options), exception_state);
}

WritableStream* Node::streamAfterHTMLUnsafe(
    ScriptState* script_state,
    V8UnionSetHTMLUnsafeOptionsOrTrustedHTMLParserOptions* options,
    ExceptionState& exception_state) {
  std::optional<FragmentParserOptions> resolved_options =
      TrustedTypesCheckForStreaming(
          FragmentParserOptions::From(options), GetExecutionContext(),
          trusted_types_names::kNode,
          trusted_types_names::kStreamAfterHTMLUnsafe, exception_state);
  if (!resolved_options) {
    return nullptr;
  }
  // See the comment in streamBeforeHTMLUnsafe().
  CHECK(!IsPseudoElement());
  ContainerNode* parent = parentNode();
  if (parent && !parent->CheckValidParentForPartialInsertion(exception_state)) {
    return nullptr;
  }
  return HTMLStream::Create(script_state, parent, nextSibling(),
                            Sanitizer::Mode::kUnsafe, *resolved_options,
                            exception_state);
}

WritableStream* Node::streamAfterHTML(ScriptState* script_state,
                                      SetHTMLOptions* options,
                                      ExceptionState& exception_state) {
  // See the comment in streamBeforeHTMLUnsafe().
  CHECK(!IsPseudoElement());
  ContainerNode* parent = parentNode();
  if (parent && !parent->CheckValidParentForPartialInsertion(exception_state)) {
    return nullptr;
  }
  return HTMLStream::Create(script_state, parent, nextSibling(),
                            Sanitizer::Mode::kSafe,
                            FragmentParserOptions(options), exception_state);
}

WritableStream* Node::streamReplaceWithHTMLUnsafe(
    ScriptState* script_state,
    V8UnionSetHTMLUnsafeOptionsOrTrustedHTMLParserOptions* options,
    ExceptionState& exception_state) {
  std::optional<FragmentParserOptions> resolved_options =
      TrustedTypesCheckForStreaming(
          FragmentParserOptions::From(options), GetExecutionContext(),
          trusted_types_names::kNode,
          trusted_types_names::kStreamReplaceWithHTMLUnsafe, exception_state);
  if (!resolved_options) {
    return nullptr;
  }
  // See the comment in streamBeforeHTMLUnsafe().
  CHECK(!IsPseudoElement());
  ContainerNode* parent = parentNode();
  if (parent && !parent->CheckValidParentForPartialInsertion(exception_state)) {
    return nullptr;
  }
  return HTMLStream::Create(script_state, parent, nextSibling(),
                            Sanitizer::Mode::kUnsafe, *resolved_options,

                            exception_state, [&]() { remove(); });
}

WritableStream* Node::streamReplaceWithHTML(ScriptState* script_state,
                                            SetHTMLOptions* options,
                                            ExceptionState& exception_state) {
  // See the comment in streamBeforeHTMLUnsafe().
  CHECK(!IsPseudoElement());
  ContainerNode* parent = parentNode();
  if (parent && !parent->CheckValidParentForPartialInsertion(exception_state)) {
    return nullptr;
  }
  return HTMLStream::Create(
      script_state, parent, nextSibling(), Sanitizer::Mode::kSafe,
      FragmentParserOptions(options), exception_state, [&]() { remove(); });
}

void Node::replaceWith(
    const HeapVector<Member<V8UnionNodeOrStringOrTrustedScript>>& nodes,
    ExceptionState& exception_state) {
  ContainerNode* parent = parentNode();
  if (!parent) {
    return;
  }
  Node* viable_next_sibling = FindViableNextSibling(*this, nodes);
  VectorOf<Node> node_vector =
      ConvertNodeUnionsIntoNodes(nodes, GetDocument(), exception_state);
  if (exception_state.HadException()) {
    return;
  }
  if (parent == parentNode()) {
    parent->ReplaceChild(node_vector, this, exception_state);
  } else {
    parent->InsertBefore(node_vector, viable_next_sibling, exception_state);
  }
}

// https://dom.spec.whatwg.org/#dom-parentnode-replacechildren
void Node::replaceChildren(
    const HeapVector<Member<V8UnionNodeOrStringOrTrustedScript>>& node_unions,
    ExceptionState& exception_state) {
  auto* this_node = DynamicTo<ContainerNode>(this);
  if (!this_node) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kHierarchyRequestError,
        "This node type does not support this method.");
    return;
  }

  VectorOf<Node> nodes =
      ConvertNodeUnionsIntoNodes(node_unions, GetDocument(), exception_state);
  if (exception_state.HadException()) {
    return;
  }
  this_node->ReplaceChildren(nodes, exception_state);
}

void Node::remove(ExceptionState& exception_state) {
  if (ContainerNode* parent = parentNode()) {
    parent->RemoveChild(this, exception_state);
  }
}

void Node::remove() {
  remove(ASSERT_NO_EXCEPTION);
}

Element* Node::previousElementSibling() {
  return ElementTraversal::PreviousSibling(*this);
}

Element* Node::nextElementSibling() {
  return ElementTraversal::NextSibling(*this);
}

Node* Node::cloneNode(bool deep, ExceptionState& exception_state) const {
  // https://dom.spec.whatwg.org/#dom-node-clonenode

  // 1. If this is a shadow root, then throw a "NotSupportedError" DOMException.
  if (IsShadowRoot()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kNotSupportedError,
                                      "ShadowRoot nodes are not clonable.");
    return nullptr;
  }

  // 2. Return a clone of this, with the clone children flag set if deep is
  // true, and the clone shadows flag set if this is a DocumentFragment whose
  // host is an HTML template element.
  NodeCloningData data;
  if (deep) {
    data.Put(CloneOption::kIncludeDescendants);
  }
  return Clone(GetDocument(), data, /*append_to*/ nullptr,
               /*fallback_registry*/ nullptr);
}

Node* Node::cloneNode(bool deep) const {
  return cloneNode(deep, ASSERT_NO_EXCEPTION);
}

void Node::normalize() {
  // Go through the subtree beneath us, normalizing all nodes. This means that
  // any two adjacent text nodes are merged and any empty text nodes are
  // removed.

  Node* node = this;
  while (Node* first_child = node->firstChild()) {
    node = first_child;
  }
  while (node) {
    if (node == this) {
      break;
    }

    if (node->getNodeType() == kTextNode) {
      node = To<Text>(node)->MergeNextSiblingNodesIfPossible();
    } else {
      node = NodeTraversal::NextPostOrder(*node);
    }
  }
}

LayoutBox* Node::GetLayoutBox() const {
  return DynamicTo<LayoutBox>(GetLayoutObject());
}

LayoutBoxModelObject* Node::GetLayoutBoxModelObject() const {
  return DynamicTo<LayoutBoxModelObject>(GetLayoutObject());
}

PhysicalRect Node::BoundingBox() const {
  if (GetLayoutObject()) {
    return PhysicalRect(GetLayoutObject()->AbsoluteBoundingBoxRect());
  }
  return PhysicalRect();
}

gfx::Rect Node::PixelSnappedBoundingBox() const {
  return ToPixelSnappedRect(BoundingBox());
}

PhysicalRect Node::BoundingBoxForScrollIntoView() const {
  if (GetLayoutObject()) {
    return GetLayoutObject()->AbsoluteBoundingBoxRectForScrollIntoView();
  }

  return PhysicalRect();
}

Node& Node::ShadowIncludingRoot() const {
  if (isConnected()) {
    return GetDocument();
  }
  Node* root = const_cast<Node*>(this);
  while (Node* host = root->OwnerShadowHost()) {
    root = host;
  }
  while (Node* ancestor = root->parentNode()) {
    root = ancestor;
  }
  DCHECK(!root->OwnerShadowHost());
  return *root;
}

void Node::SetIsLink(bool is_link) {
  SetFlag(is_link && !SVGImage::IsInSVGImage(To<Element>(this)), kIsLinkFlag);
}

void Node::SetNeedsStyleInvalidation() {
  DCHECK(IsContainerNode());
  DCHECK(!GetDocument().InvalidationDisallowed());
  SetFlag(kNeedsStyleInvalidationFlag);
  MarkAncestorsWithChildNeedsStyleInvalidation();
}

void Node::MarkAncestorsWithChildNeedsStyleInvalidation() {
  ScriptForbiddenScope forbid_script_during_raw_iteration;
  ContainerNode* ancestor = ParentOrShadowHostNode();
  bool parent_dirty = ancestor && ancestor->NeedsStyleInvalidation();
  for (; ancestor && !ancestor->ChildNeedsStyleInvalidation();
       ancestor = ancestor->ParentOrShadowHostNode()) {
    if (!ancestor->isConnected()) {
      return;
    }
    ancestor->SetChildNeedsStyleInvalidation();
    if (ancestor->NeedsStyleInvalidation()) {
      break;
    }
  }
  if (!isConnected()) {
    return;
  }
  // If the parent node is already dirty, we can keep the same invalidation
  // root. The early return here is a performance optimization.
  if (parent_dirty) {
    return;
  }
  GetDocument().GetStyleEngine().UpdateStyleInvalidationRoot(ancestor, this);
  GetDocument().ScheduleLayoutTreeUpdateIfNeeded();
}

void Node::MarkSubtreeNeedsStyleRecalcForFontUpdates() {
  if (GetStyleChangeType() == kSubtreeStyleChange) {
    return;
  }

  if (auto* element = DynamicTo<Element>(this)) {
    const ComputedStyle* style = element->GetComputedStyle();
    if (!style) {
      return;
    }

    // We require font-specific metrics to resolve length units 'ex' and 'ch',
    // and to compute the adjusted font size when 'font-size-adjust' is set. All
    // other style computations are unaffected by font loading.
    if (!NeedsStyleRecalc()) {
      if (style->DependsOnFontMetrics() ||
          element->PseudoElementStylesDependOnFontMetrics()) {
        SetNeedsStyleRecalc(
            kLocalStyleChange,
            StyleChangeReasonForTracing::Create(style_change_reason::kFonts));
      }
    }

    if (Node* shadow_root = GetShadowRoot()) {
      shadow_root->MarkSubtreeNeedsStyleRecalcForFontUpdates();
    }
  }

  for (Node* child = firstChild(); child; child = child->nextSibling()) {
    child->MarkSubtreeNeedsStyleRecalcForFontUpdates();
  }
}

bool Node::ShouldSkipMarkingStyleDirty() const {
  // If our parent element does not have a computed style, it's not necessary to
  // mark this node for style recalc.
  if (Element* parent = GetStyleRecalcParent()) {
    return !parent->GetComputedStyle();
  }
  if (const Element* element = DynamicTo<Element>(this)) {
    const Element* root_element = GetDocument().documentElement();
    if (!root_element || element == root_element) {
      // This is the root element, or we are about to insert the root element.
      // Should always allow marking it dirty.
      return false;
    }
    // This is an element outside the flat tree without a parent. Should only
    // mark dirty if it has a computed style.
    //
    // We may end up with a ComputedStyle outside the flat tree for moveBefore
    // if we move an element under a shadow host or a slot while slot assignment
    // is pending recalc. If the element remains outside the flat tree after
    // slot assignment recalc, it will be detached there.
    const Element* parent = parentElement();
    if (parent && parent->GetComputedStyle() &&
        (GetSlotAssignmentRoot() ||
         ToHTMLSlotElementIfSupportsAssignmentOrNull(*parent))) {
      return !element->GetComputedStyle();
    }
  }
  // Node is outside the flat tree and does not need to be marked for style
  // recalc.
  return true;
}

namespace {

bool IsNodeInFlatTree(const Node& node, const Element* style_parent) {
  const ComputedStyle* current_style = nullptr;
  if (const Element* element = DynamicTo<Element>(node)) {
    current_style = element->GetComputedStyle();
    if (current_style && !style_parent && !element->IsDocumentElement()) {
      // An element which does not have a GetStyleRecalcParent(), and is not
      // the documentElement, does not take part in the flat tree with the
      // current slot assignments. They still may have a non-null ComputedStyle
      // if they have been inserted in their current position with moveBefore().
      //
      // The ComputedStyle will be cleared if the next slot assignment decides
      // it is not part of the flat tree.
      //
      // Return early here to make sure we do not attempt to use elements
      // outside the flat to update the recalc root below since they won't be
      // reached during the style recalc pass when outside the flat tree.
      return false;
    }
  }
  if (!current_style && style_parent) {
    current_style = style_parent->GetComputedStyle();
  }
  return true;
}

}  // namespace

void Node::MarkAncestorsWithChildNeedsStyleRecalc() {
  Element* style_parent = GetStyleRecalcParent();
  bool parent_dirty = style_parent && style_parent->IsDirtyForStyleRecalc();
  Element* ancestor = style_parent;
  for (; ancestor && !ancestor->ChildNeedsStyleRecalc();
       ancestor = ancestor->GetStyleRecalcParent()) {
    if (!ancestor->isConnected()) {
      return;
    }
    ancestor->SetChildNeedsStyleRecalc();
    if (ancestor->IsDirtyForStyleRecalc()) {
      break;
    }
    // If we reach a locked ancestor, we should abort since the ancestor marking
    // will be done when the lock is committed.
    if (ancestor->ChildStyleRecalcBlockedByDisplayLock()) {
      break;
    }
  }
  if (!isConnected()) {
    return;
  }
  // If the parent node is already dirty, we can keep the same recalc root. The
  // early return here is a performance optimization.
  // However, if `this` already has ChildNeedsStyleRecalc() (e.g., when
  // reconnecting dirty bits kept below a display lock or moved via
  // moveBefore()), clean descendants of `this` may already have
  // ChildNeedsStyleRecalc() set. In that case, we must still update the recalc
  // root so a single root at or above `style_parent` becomes a common root;
  // otherwise, a later invalidation stopping at such a clean descendant would
  // replace the single root and leave `style_parent` dirty without a pending
  // recalc.
  if (parent_dirty && !ChildNeedsStyleRecalc()) {
    return;
  }
  // If we are outside the flat tree we should not update the recalc root
  // because we should not traverse those nodes from StyleEngine::RecalcStyle().
  if (!IsNodeInFlatTree(*this, style_parent)) {
    return;
  }
  // If we're in a locked subtree, then we should not update the style recalc
  // roots. These would be updated when we commit the lock. If we have locked
  // display locks somewhere in the document, we iterate up the ancestor chain
  // to check if we're in one such subtree.
  if (GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount() >
      0) {
    for (Element* ancestor_copy = ancestor; ancestor_copy;
         ancestor_copy = ancestor_copy->GetStyleRecalcParent()) {
      if (ancestor_copy->ChildStyleRecalcBlockedByDisplayLock()) {
        return;
      }
    }
  }

  GetDocument().GetStyleEngine().UpdateStyleRecalcRoot(ancestor, this);
  GetDocument().ScheduleLayoutTreeUpdateIfNeeded();
}

Element* Node::FlatTreeParentForChildDirty() const {
  if (IsPseudoElement()) {
    return ParentOrShadowHostElement();
  }
  if (IsChildOfShadowHost()) {
    return AssignedSlotWithoutRecalc();
  }
  Element* parent = ParentOrShadowHostElement();
  if (HTMLSlotElement* slot =
          ToHTMLSlotElementIfSupportsAssignmentOrNull(parent)) {
    if (slot->HasAssignedNodesNoRecalc()) {
      return nullptr;
    }
  }
  return parent;
}

void Node::MarkAncestorsWithChildNeedsReattachLayoutTree() {
  DCHECK(isConnected());
  Element* ancestor = GetReattachParent();
  bool parent_dirty = ancestor && ancestor->IsDirtyForRebuildLayoutTree();
  DCHECK(!ancestor || !ChildNeedsReattachLayoutTree() ||
         !ancestor->ChildNeedsReattachLayoutTree() || NeedsReattachLayoutTree())
      << "If both this and the parent are already marked with "
         "ChildNeedsReattachLayoutTree(), something is broken and "
         "UpdateLayoutTreeRebuildRoot() will be confused about common "
         "ancestors.";
  for (; ancestor && !ancestor->ChildNeedsReattachLayoutTree();
       ancestor = ancestor->GetReattachParent()) {
    ancestor->SetChildNeedsReattachLayoutTree();
    if (ancestor->IsDirtyForRebuildLayoutTree()) {
      break;
    }

    // If we reach a locked ancestor, we should abort since the ancestor marking
    // will be done when the context is unlocked.
    if (ancestor->ChildStyleRecalcBlockedByDisplayLock()) {
      break;
    }
  }
  // If the parent node is already dirty, we can keep the same rebuild root. The
  // early return here is a performance optimization.
  if (parent_dirty) {
    return;
  }

  // If we're in a locked subtree, then we should not update the layout tree
  // rebuild root. It would be updated when we unlock the context. In other
  // words, the only way we have a node in the locked subtree is if the ancestor
  // has a locked display lock context or it is dirty for reattach. In either of
  // those cases, we have a dirty bit trail up to the display lock context,
  // which will be propagated when the lock is removed.
  if (GetDocument().GetDisplayLockDocumentState().LockedDisplayLockCount() >
      0) {
    for (Element* ancestor_copy = ancestor; ancestor_copy;
         ancestor_copy = ancestor_copy->GetReattachParent()) {
      if (ancestor_copy->ChildStyleRecalcBlockedByDisplayLock()) {
        return;
      }
    }
  }
  GetDocument().GetStyleEngine().UpdateLayoutTreeRebuildRoot(ancestor, this);
}

void Node::SetNeedsReattachLayoutTree() {
  DCHECK(GetDocument().InStyleRecalc());
  DCHECK(GetDocument().GetStyleEngine().MarkReattachAllowed());
  DCHECK(!GetDocument().InvalidationDisallowed());
  DCHECK(IsElementNode() || IsTextNode());
  DCHECK(InActiveDocument());
  SetFlag(kNeedsReattachLayoutTree);
  MarkAncestorsWithChildNeedsReattachLayoutTree();
}

void Node::SetNeedsStyleRecalc(StyleChangeType change_type,
                               const StyleChangeReasonForTracing& reason) {
  DCHECK(GetDocument().GetStyleEngine().MarkStyleDirtyAllowed());
  DCHECK(!GetDocument().InvalidationDisallowed());
  DCHECK(change_type != kNoStyleChange);
  DCHECK(IsElementNode() || IsTextNode());

  if (!InActiveDocument()) {
    return;
  }
  if (ShouldSkipMarkingStyleDirty()) {
    return;
  }

  DEVTOOLS_TIMELINE_TRACE_EVENT_INSTANT_WITH_CATEGORIES(
      TRACE_DISABLED_BY_DEFAULT("devtools.timeline.invalidationTracking"),
      "StyleRecalcInvalidationTracking",
      inspector_style_recalc_invalidation_tracking_event::Data, this,
      change_type, reason);

  StyleChangeType existing_change_type = GetStyleChangeType();
  if (change_type > existing_change_type) {
    SetStyleChange(change_type);
  }

  if (existing_change_type == kNoStyleChange) {
    MarkAncestorsWithChildNeedsStyleRecalc();
  }

  // NOTE: If we are being called from SetNeedsAnimationStyleRecalc(), the
  // AnimationStyleChange bit may be reset to 'true'.
  if (auto* this_element = DynamicTo<Element>(this)) {
    this_element->SetAnimationStyleChange(false);
  }

  if (auto* svg_element = DynamicTo<SVGElement>(this)) {
    // Display-lock containment validation only updates this element's own lock
    // state and `SkipsContents()` flag, which `<use>` shadow instances compute
    // independently (and may live outside an active interleaving root).
    if (!GetDocument()
             .GetDisplayLockDocumentState()
             .InContainmentValidation()) {
      svg_element->SetNeedsStyleRecalcForInstances(change_type, reason);
    }
  }
}

void Node::ClearNeedsStyleRecalc() {
  node_flags_ &= ~kStyleChangeMask;
  ClearFlag(kForceReattachLayoutTree);
  if (!data_) {
    return;
  }
  if (auto* element = DynamicTo<Element>(this)) {
    element->SetAnimationStyleChange(false);
  }
}

bool Node::InActiveDocument() const {
  return isConnected() && GetDocument().IsActive();
}

bool Node::ShouldHaveFocusAppearance() const {
  DCHECK(IsFocused());
  return true;
}

void Node::FocusabilityLost() {
  if (IsA<HTMLFormElement>(this) || IsA<HTMLFormControlElement>(this)) {
    GetDocument().DidChangeFormRelatedElementDynamically(
        DynamicTo<HTMLElement>(this), WebFormRelatedChangeType::kHide);
  }
}

LinkHighlightCandidate Node::IsLinkHighlightCandidate() const {
  if (const LayoutObject* layout_object = GetLayoutObject()) {
    const ECursor cursor = layout_object->Style().Cursor();
    if (cursor == ECursor::kPointer) {
      return LinkHighlightCandidate::kYes;
    }
    if (cursor != ECursor::kAuto) {
      return LinkHighlightCandidate::kNo;
    }
    if (EventHandler::UsesHandCursor(this)) {
      return LinkHighlightCandidate::kYes;
    }
  }
  return LinkHighlightCandidate::kMayBe;
}

unsigned Node::NodeIndex() const {
  const Node* temp_node = previousSibling();
  unsigned count = 0;
  for (count = 0; temp_node; count++) {
    temp_node = temp_node->previousSibling();
  }
  return count;
}

NodeListsNodeData* Node::NodeLists() {
  return data_ ? data_->NodeLists() : nullptr;
}

const NodeListsNodeData* Node::NodeLists() const {
  return data_ ? data_->NodeLists() : nullptr;
}

void Node::ClearNodeLists() {
  RareData()->ClearNodeLists();
}

FlatTreeNodeData& Node::EnsureFlatTreeNodeData() {
  return EnsureRareData().EnsureFlatTreeNodeData().RefreshNodeAndUnwrap(*this);
}

FlatTreeNodeData* Node::GetFlatTreeNodeData() const {
  if (!data_) {
    return nullptr;
  }
  return RareData()->GetFlatTreeNodeData();
}

void Node::ClearFlatTreeNodeData() {
  if (FlatTreeNodeData* data = GetFlatTreeNodeData()) {
    data->Clear();
  }
}

void Node::ClearFlatTreeNodeDataIfHostChanged(const ContainerNode& parent) {
  if (FlatTreeNodeData* data = GetFlatTreeNodeData()) {
    if (HTMLSlotElement* slot = data->AssignedSlot()) {
      ShadowRoot* shadow_root = parent.GetShadowRoot();
      if (!shadow_root || !slot->SupportsAssignment() ||
          slot->ContainingShadowRoot() != shadow_root) {
        data->Clear();
      }
    }
  }
}

bool Node::IsDescendantOf(const Node* other) const {
  DCHECK(this);  // Necessary for clusterfuzz tooling to get a useful backtrace

  // Return true if other is an ancestor of this, otherwise false
  if (!other || isConnected() != other->isConnected()) {
    return false;
  }
  if (other->GetTreeScope() != GetTreeScope()) {
    return false;
  }
  if (other->IsTreeScope()) {
    return !IsTreeScope();
  }
  for (const ContainerNode* n = parentNode(); n; n = n->parentNode()) {
    if (n == other) {
      return true;
    }
  }
  return false;
}

bool Node::IsDescendantOrShadowDescendantOf(const Node* other) const {
  if (IsDescendantOf(other)) {
    return true;
  }

  for (auto* host = OwnerShadowHost(); host; host = host->OwnerShadowHost()) {
    if (other->contains(host)) {
      return true;
    }
  }
  return false;
}

bool Node::contains(const Node* node) const {
  if (!node) {
    return false;
  }
  return this == node || node->IsDescendantOf(this);
}

bool Node::IsShadowIncludingInclusiveAncestorOf(const Node& node) const {
  return this == &node || IsShadowIncludingAncestorOf(node);
}

bool Node::IsShadowIncludingAncestorOf(const Node& node) const {
  // In the following case, contains(host) below returns true.
  if (this == &node) {
    return false;
  }

  if (GetDocument() != node.GetDocument()) {
    return false;
  }

  if (isConnected() != node.isConnected()) {
    return false;
  }

  auto* this_node = DynamicTo<ContainerNode>(this);
  bool has_children = this_node && this_node->HasChildren();
  bool has_shadow = IsShadowHost(this);
  if (!has_children && !has_shadow) {
    return false;
  }

  for (const Node* host = &node; host; host = host->OwnerShadowHost()) {
    if (GetTreeScope() == host->GetTreeScope()) {
      return contains(host);
    }
  }

  return false;
}

bool Node::ContainsIncludingHostElements(const Node& node) const {
  const Node* current = &node;
  do {
    if (current == this) {
      return true;
    }
    auto* curr_fragment = DynamicTo<DocumentFragment>(current);
    if (curr_fragment && curr_fragment->IsTemplateContent()) {
      current =
          static_cast<const TemplateContentDocumentFragment*>(current)->Host();
    } else {
      current = current->ParentOrShadowHostNode();
    }
  } while (current);
  return false;
}

bool Node::ContainsViaFlatTree(const Node& node) const {
  const Node* current = &node;
  do {
    if (current == this) {
      return true;
    }
    current = FlatTreeTraversal::Parent(*current);
  } while (current);
  return false;
}

Node* Node::CommonAncestor(const Node& other,
                           ContainerNode* (*parent)(const Node&)) const {
  if (this == other) {
    return const_cast<Node*>(this);
  }
  if (GetDocument() != other.GetDocument()) {
    return nullptr;
  }
  int this_depth = 0;
  for (const Node* node = this; node; node = parent(*node)) {
    if (node == &other) {
      return const_cast<Node*>(node);
    }
    this_depth++;
  }
  int other_depth = 0;
  for (const Node* node = &other; node; node = parent(*node)) {
    if (node == this) {
      return const_cast<Node*>(this);
    }
    other_depth++;
  }
  const Node* this_iterator = this;
  const Node* other_iterator = &other;
  if (this_depth > other_depth) {
    for (int i = this_depth; i > other_depth; --i) {
      this_iterator = parent(*this_iterator);
    }
  } else if (other_depth > this_depth) {
    for (int i = other_depth; i > this_depth; --i) {
      other_iterator = parent(*other_iterator);
    }
  }
  while (this_iterator) {
    if (this_iterator == other_iterator) {
      return const_cast<Node*>(this_iterator);
    }
    this_iterator = parent(*this_iterator);
    other_iterator = parent(*other_iterator);
  }
  DCHECK(!other_iterator);
  return nullptr;
}

void Node::ReattachLayoutTree(AttachContext& context) {
  context.performing_reattach = true;
  ReattachHookScope reattach_scope(*this);

  DetachLayoutTree(DetachReason::kReattach);
  AttachLayoutTree(context);
  DCHECK(!NeedsReattachLayoutTree());
}

void Node::AttachLayoutTree(AttachContext& context) {
  DCHECK(GetDocument().InStyleRecalc() || IsDocumentNode() ||
         GetDocument().GetStyleEngine().InScrollMarkersAttachment());
  DCHECK(!GetDocument().Lifecycle().InDetach());
  DCHECK(!context.performing_reattach ||
         GetDocument().GetStyleEngine().InRebuildLayoutTree());

#if DCHECK_IS_ON()
  const LayoutObject* layout_object = GetLayoutObject();
  DCHECK(!layout_object ||
         (layout_object->HasStyle() &&
          (layout_object->Parent() || IsA<LayoutView>(layout_object))));
#endif

  ClearNeedsReattachLayoutTree();

  if (AXObjectCache* cache = GetDocument().ExistingAXObjectCache()) {
    cache->NodeIsAttached(this);
  }

  if (context.performing_reattach) {
    ReattachHookScope::NotifyAttach(*this);
  }

  if (RuntimeEnabledFeatures::DisplayLockLayoutObjectEligibilityEnabled()) {
    if (auto* element = DynamicTo<Element>(this)) {
      if (DisplayLockContext* display_lock_context =
              element->GetDisplayLockContext()) {
        display_lock_context->DidAttachLayoutTree();
      }
    }
  }
}

void Node::DetachLayoutTree(DetachReason reason) {
  DetachLayoutTree(reason, /*dom_children_already_detached=*/false);
}

void Node::DetachLayoutTree(DetachReason reason,
                            bool dom_children_already_detached) {
  DCHECK(GetDocument().Lifecycle().StateAllowsDetach() ||
         GetDocument().GetStyleEngine().InInterleavedStyleRecalc() ||
         GetDocument().GetStyleEngine().InScrollMarkersAttachment());
  DCHECK(reason != DetachReason::kReattach ||
         GetDocument().GetStyleEngine().InRebuildLayoutTree() ||
         GetDocument().GetStyleEngine().InScrollMarkersAttachment());
  DCHECK(reason != DetachReason::kAtomicMove ||
         RuntimeEnabledFeatures::MoveBeforeEagerDetachLayoutTreeEnabled());
  DocumentLifecycle::DetachScope will_detach(GetDocument().Lifecycle());

  if (auto* cache = GetDocument().ExistingAXObjectCache()) {
    cache->RemoveSubtree(this, /*remove_root=*/true, /*notify_parent=*/true,
                         dom_children_already_detached);
  }

  if (reason == DetachReason::kReattach) {
    ReattachHookScope::NotifyDetach(*this);
  }

  if (GetLayoutObject()) {
    GetLayoutObject()->DestroyAndCleanupAnonymousWrappers(
        /*performing_reattach=*/reason == DetachReason::kReattach);
  }
  SetLayoutObject(nullptr);
  if (reason == DetachReason::kRemove) {
    // We are clearing the ComputedStyle for elements, which means we should not
    // need to recalc style. Also, this way we can detect if we need to remove
    // this Node as a StyleRecalcRoot if this detach is because the node is
    // removed from the flat tree. That is necessary because we are not allowed
    // to have a style recalc root outside the flat tree when traversing the
    // flat tree for style recalc
    // (see StyleRecalcRoot::FlatTreePositionChanged()).
    ClearNeedsStyleRecalc();
    ClearChildNeedsStyleRecalc();
  }
}

void Node::SetForceReattachLayoutTree() {
  DCHECK(!GetDocument().GetStyleEngine().InRebuildLayoutTree());
  DCHECK(IsElementNode() || IsTextNode());
  if (GetForceReattachLayoutTree()) {
    return;
  }
  if (!InActiveDocument()) {
    return;
  }
  if (Element* element = DynamicTo<Element>(this)) {
    if (!element->GetComputedStyle()) {
      DCHECK(!GetLayoutObject());
      return;
    }
  } else {
    DCHECK(IsTextNode());
    if (!GetLayoutObject() && ShouldSkipMarkingStyleDirty()) {
      return;
    }
  }
  SetFlag(kForceReattachLayoutTree);
  if (!NeedsStyleRecalc()) {
    // Make sure we traverse down to this node during style recalc.
    MarkAncestorsWithChildNeedsStyleRecalc();
  }
}

bool Node::NeedsWhitespaceChildrenUpdate() const {
  if (const auto* layout_object = GetLayoutObject()) {
    return layout_object->WhitespaceChildrenMayChange();
  }
  return false;
}

bool Node::NeedsLayoutSubtreeUpdate() const {
  if (const auto* layout_object = GetLayoutObject()) {
    return layout_object->WhitespaceChildrenMayChange() ||
           layout_object->WasNotifiedOfSubtreeChange();
  }
  return false;
}

// FIXME: Shouldn't these functions be in the editing code?  Code that asks
// questions about HTML in the core DOM class is obviously misplaced.
bool Node::CanStartSelection() const {
  if (DisplayLockUtilities::LockedAncestorPreventingPaint(*this)) {
    if (const Element* element =
            FlatTreeTraversal::InclusiveParentElement(*this)) {
      GetDocument().UpdateStyleAndLayoutTreeForElement(
          element, DocumentUpdateReason::kSelection);
    }
  }
  if (IsEditable(*this)) {
    return true;
  }

  if (GetLayoutObject()) {
    const ComputedStyle& style = GetLayoutObject()->Style();
    EUserSelect user_select = style.UsedUserSelect();
    if (user_select == EUserSelect::kNone) {
      return false;
    }
    // We allow selections to begin within |user-select: text/all| sub trees
    // but not if the element is draggable.
    if (style.UserDrag() != EUserDrag::kElement &&
        (user_select == EUserSelect::kText ||
         user_select == EUserSelect::kAll)) {
      return true;
    }
  }
  ContainerNode* parent = FlatTreeTraversal::Parent(*this);
  return !parent || parent->CanStartSelection();
}

bool Node::IsRichlyEditableForAccessibility() const {
#if DCHECK_IS_ON()  // Required in order to get Lifecycle().ToString()
  DCHECK_GE(GetDocument().Lifecycle().GetState(),
            DocumentLifecycle::kStyleClean)
      << "Unclean document style at lifecycle state "
      << GetDocument().Lifecycle().ToString();
#endif  // DCHECK_IS_ON()

  return IsRichlyEditable(*this);
}

void Node::NotifyPriorityScrollAnchorStatusChanged() {
  auto* node = this;
  while (node && !node->GetLayoutObject()) {
    node = FlatTreeTraversal::Parent(*node);
  }
  if (node) {
    DCHECK(node->GetLayoutObject());
    node->GetLayoutObject()->NotifyPriorityScrollAnchorStatusChanged();
  }
}

bool Node::IsActiveSlot() const {
  return ToHTMLSlotElementIfSupportsAssignmentOrNull(*this);
}

AtomicString Node::SlotName() const {
  DCHECK(IsSlotable());
  if (IsElementNode()) {
    return HTMLSlotElement::NormalizeSlotName(
        To<Element>(*this).FastGetAttribute(html_names::kSlotAttr));
  }
  DCHECK(IsTextNode());
  return g_empty_atom;
}

ShadowRoot* Node::ParentElementShadowRoot() const {
  Element* parent = parentElement();
  return parent ? parent->GetShadowRoot() : nullptr;
}

bool Node::IsChildOfShadowHost() const {
  return ParentElementShadowRoot();
}

ShadowRoot* Node::ShadowRootOfParent() const {
  if (Element* parent = parentElement()) {
    return parent->GetShadowRoot();
  }
  return nullptr;
}

Element* Node::OwnerShadowHost() const {
  if (ShadowRoot* root = ContainingShadowRoot()) {
    return &root->host();
  }
  return nullptr;
}

ShadowRoot* Node::ContainingShadowRoot() const {
  Node& root = GetTreeScope().RootNode();
  return DynamicTo<ShadowRoot>(root);
}

Node* Node::NonBoundaryShadowTreeRootNode() {
  DCHECK(!IsShadowRoot());
  Node* root = this;
  while (root) {
    if (root->IsShadowRoot()) {
      return root;
    }
    Node* parent = root->ParentOrShadowHostNode();
    if (parent && parent->IsShadowRoot()) {
      return root;
    }
    root = parent;
  }
  return nullptr;
}

ContainerNode* Node::NonShadowBoundaryParentNode() const {
  ContainerNode* parent = parentNode();
  return parent && !parent->IsShadowRoot() ? parent : nullptr;
}

Element* Node::ParentOrShadowHostElement() const {
  ContainerNode* parent = ParentOrShadowHostNode();
  if (!parent) {
    return nullptr;
  }

  if (auto* shadow_root = DynamicTo<ShadowRoot>(parent)) {
    return &shadow_root->host();
  }

  return DynamicTo<Element>(parent);
}

ContainerNode* Node::ParentOrShadowHostOrTemplateHostNode() const {
  auto* this_fragment = DynamicTo<DocumentFragment>(this);
  if (this_fragment && this_fragment->IsTemplateContent()) {
    return static_cast<const TemplateContentDocumentFragment*>(this)->Host();
  }
  return ParentOrShadowHostNode();
}

TreeScope& Node::OriginatingTreeScope() const {
  if (const SVGElement* svg_element = DynamicTo<SVGElement>(this)) {
    if (const SVGElement* corr_element = svg_element->CorrespondingElement()) {
      DCHECK(!corr_element->CorrespondingElement());
      return corr_element->GetTreeScope();
    }
  }
  return GetTreeScope();
}

Document* Node::ownerDocument() const {
  Document* doc = &GetDocument();
  return doc == this ? nullptr : doc;
}

const KURL& Node::baseURI() const {
  return GetDocument().BaseURL();
}

bool Node::isEqualNode(Node* other) const {
  if (!other) {
    return false;
  }

  NodeType node_type = getNodeType();
  if (node_type != other->getNodeType()) {
    return false;
  }

  if (nodeValue() != other->nodeValue()) {
    return false;
  }

  if (auto* this_attr = DynamicTo<Attr>(this)) {
    auto* other_attr = To<Attr>(other);
    if (this_attr->localName() != other_attr->localName()) {
      return false;
    }

    if (this_attr->namespaceURI() != other_attr->namespaceURI()) {
      return false;
    }
  } else if (auto* this_element = DynamicTo<Element>(this)) {
    auto* other_element = DynamicTo<Element>(other);
    if (this_element->TagQName() != other_element->TagQName()) {
      return false;
    }

    if (!this_element->HasEquivalentAttributes(*other_element)) {
      return false;
    }
  } else if (nodeName() != other->nodeName()) {
    return false;
  }

  Node* child = firstChild();
  Node* other_child = other->firstChild();

  while (child) {
    if (!child->isEqualNode(other_child)) {
      return false;
    }

    child = child->nextSibling();
    other_child = other_child->nextSibling();
  }

  if (other_child) {
    return false;
  }

  if (const auto* document_type_this = DynamicTo<DocumentType>(this)) {
    const auto* document_type_other = To<DocumentType>(other);

    if (document_type_this->publicId() != document_type_other->publicId()) {
      return false;
    }

    if (document_type_this->systemId() != document_type_other->systemId()) {
      return false;
    }
  }

  return true;
}

bool Node::isDefaultNamespace(
    const AtomicString& namespace_uri_maybe_empty) const {
  // https://dom.spec.whatwg.org/#dom-node-isdefaultnamespace

  // 1. If namespace is the empty string, then set it to null.
  const AtomicString& namespace_uri = namespace_uri_maybe_empty.empty()
                                          ? g_null_atom
                                          : namespace_uri_maybe_empty;

  // 2. Let defaultNamespace be the result of running locate a namespace for
  // context object using null.
  const AtomicString& default_namespace = lookupNamespaceURI(String());

  // 3. Return true if defaultNamespace is the same as namespace, and false
  // otherwise.
  return namespace_uri == default_namespace;
}

const AtomicString& Node::lookupPrefix(
    const AtomicString& namespace_uri) const {
  // Implemented according to
  // https://dom.spec.whatwg.org/#dom-node-lookupprefix

  if (namespace_uri.empty() || namespace_uri.IsNull()) {
    return g_null_atom;
  }

  const Element* context;

  switch (getNodeType()) {
    case kElementNode:
      context = To<Element>(this);
      break;
    case kDocumentNode:
      context = To<Document>(this)->documentElement();
      break;
    case kDocumentFragmentNode:
    case kDocumentTypeNode:
      context = nullptr;
      break;
    case kAttributeNode:
      context = To<Attr>(this)->ownerElement();
      break;
    default:
      context = parentElement();
      break;
  }

  if (!context) {
    return g_null_atom;
  }

  return context->LocateNamespacePrefix(namespace_uri);
}

const AtomicString& Node::lookupNamespaceURI(
    const String& specified_prefix) const {
  // Implemented according to
  // https://dom.spec.whatwg.org/#dom-node-lookupnamespaceuri

  // 1. If prefix is the empty string, then set it to null.
  String prefix = specified_prefix;
  if (!specified_prefix.IsNull() && specified_prefix.empty()) {
    prefix = String();
  }

  // 2. Return the result of running locate a namespace for the context object
  // using prefix.

  // https://dom.spec.whatwg.org/#locate-a-namespace
  switch (getNodeType()) {
    case kElementNode: {
      const auto& element = To<Element>(*this);

      // 1. If prefix is "xml", then return the XML namespace.
      if (prefix == g_xml_atom) {
        return xml_names::kNamespaceURI;
      }

      // 2. If prefix is "xmlns", then return the XMLNS namespace.
      if (prefix == g_xmlns_atom) {
        return xmlns_names::kNamespaceURI;
      }

      // 3. If its namespace is not null and its namespace prefix is prefix,
      // then return namespace.
      if (!element.namespaceURI().IsNull() && element.prefix() == prefix) {
        return element.namespaceURI();
      }

      // 4. If it has an attribute whose namespace is the XMLNS namespace,
      // namespace prefix is "xmlns", and local name is prefix, or if prefix is
      // null and it has an attribute whose namespace is the XMLNS namespace,
      // namespace prefix is null, and local name is "xmlns", then return its
      // value if it is not the empty string, and null otherwise.
      AttributeCollection attributes = element.Attributes();
      for (const Attribute& attr : attributes) {
        if (attr.Prefix() == g_xmlns_atom && attr.LocalName() == prefix) {
          if (!attr.Value().empty()) {
            return attr.Value();
          }
          return g_null_atom;
        }
        if (attr.LocalName() == g_xmlns_atom && prefix.IsNull()) {
          if (!attr.Value().empty()) {
            return attr.Value();
          }
          return g_null_atom;
        }
      }

      // 5. If its parent element is null, then return null.
      // 6. Return the result of running locate a namespace on its parent
      // element using prefix.
      if (Element* parent = parentElement()) {
        return parent->lookupNamespaceURI(prefix);
      }
      return g_null_atom;
    }
    case kDocumentNode:
      if (Element* de = To<Document>(this)->documentElement()) {
        return de->lookupNamespaceURI(prefix);
      }
      return g_null_atom;
    case kDocumentTypeNode:
    case kDocumentFragmentNode:
      return g_null_atom;
    case kAttributeNode: {
      const auto* attr = To<Attr>(this);
      if (attr->ownerElement()) {
        return attr->ownerElement()->lookupNamespaceURI(prefix);
      }
      return g_null_atom;
    }
    default:
      if (Element* parent = parentElement()) {
        return parent->lookupNamespaceURI(prefix);
      }
      return g_null_atom;
  }
}

String Node::textContent(bool convert_brs_to_newlines,
                         TextVisitor* visitor,
                         unsigned int max_length) const {
  // This covers ProcessingInstruction and Comment that should return their
  // value when .textContent is accessed on them, but should be ignored when
  // iterated over as a descendant of a ContainerNode.
  if (auto* character_data = DynamicTo<CharacterData>(this)) {
    return character_data->data();
  }

  // Attribute nodes have their attribute values as textContent.
  if (auto* attr = DynamicTo<Attr>(this)) {
    return attr->value();
  }

  // Documents and non-container nodes (that are not CharacterData)
  // have null textContent.
  if (IsDocumentNode() || !IsContainerNode()) {
    return String();
  }

  StringBuilder content;
  for (const Node& node : NodeTraversal::InclusiveDescendantsOf(*this)) {
    if (visitor) {
      visitor->WillVisit(node, content.length());
    }
    if (IsA<HTMLBRElement>(node) && convert_brs_to_newlines) {
      content.Append('\n');
    } else if (auto* text_node = DynamicTo<Text>(node)) {
      content.Append(text_node->data());
      // Only abridge text content when max_length is explicitly set.
      if (max_length < UINT_MAX && content.length() > max_length) {
        content.Resize(max_length);
        break;
      }
    }
  }

  return content.ReleaseString();
}

String Node::textContentForBinding() const {
  return textContent();
}

void Node::setTextContentForBinding(const V8UnionStringOrTrustedScript* value,
                                    ExceptionState& exception_state) {
  if (!value) {
    return setTextContent(g_empty_string);
  }

  switch (value->GetContentType()) {
    case V8UnionStringOrTrustedScript::ContentType::kString:
      return setTextContent(value->GetAsString());
    case V8UnionStringOrTrustedScript::ContentType::kTrustedScript:
      return setTextContent(value->GetAsTrustedScript()->toString());
  }

  NOTREACHED();
}

void Node::setTextContent(const String& text) {
  switch (getNodeType()) {
    case kAttributeNode:
    case kTextNode:
    case kCdataSectionNode:
    case kCommentNode:
    case kProcessingInstructionNode:
      setNodeValue(text);
      return;
    case kElementNode:
    case kDocumentFragmentNode: {
      // FIXME: Merge this logic into replaceChildrenWithText.
      auto* container = To<ContainerNode>(this);

      // Note: This is an intentional optimization.
      // See crbug.com/41095015, crbug.com/40553863, and crbug.com/391394132.
      // No need to do anything if the text is identical *and* there are no
      // mutation observer listeners attached.
      if (container->HasOneTextChild() &&
          To<Text>(container->firstChild())->data() == text && !text.empty() &&
          !GetDocument().MayHaveMutationObservers()) {
        return;
      }

      ChildListMutationScope mutation(*this);
      // Note: This API will not insert empty text nodes:
      // https://dom.spec.whatwg.org/#dom-node-textcontent
      container->RemoveChildren();
      if (!text.empty()) {
        container->AppendChild(GetDocument().createTextNode(text),
                               ASSERT_NO_EXCEPTION);
      }
      return;
    }
    case kDocumentNode:
    case kDocumentTypeNode:
      // Do nothing.
      return;
  }
  NOTREACHED();
}

uint16_t Node::compareDocumentPosition(const Node* other_node,
                                       ShadowTreesTreatment treatment) const {
  if (other_node == this) {
    return kDocumentPositionEquivalent;
  }

  const auto* attr1 = DynamicTo<Attr>(this);
  const Attr* attr2 = DynamicTo<Attr>(other_node);

  const Node* start1 = attr1 ? attr1->ownerElement() : this;
  const Node* start2 = attr2 ? attr2->ownerElement() : other_node;

  // If either of start1 or start2 is null, then we are disconnected, since one
  // of the nodes is an orphaned attribute node.
  if (!start1 || !start2) {
    uint16_t direction = (this > other_node) ? kDocumentPositionPreceding
                                             : kDocumentPositionFollowing;
    return kDocumentPositionDisconnected |
           kDocumentPositionImplementationSpecific | direction;
  }

  HeapVector<Member<const Node>, 16> chain1;
  HeapVector<Member<const Node>, 16> chain2;
  if (attr1) {
    chain1.push_back(attr1);
  }
  if (attr2) {
    chain2.push_back(attr2);
  }

  if (attr1 && attr2 && start1 == start2 && start1) {
    // We are comparing two attributes on the same node. Crawl our attribute map
    // and see which one we hit first.
    const Element* owner1 = attr1->ownerElement();
    AttributeCollection attributes = owner1->Attributes();
    for (const Attribute& attr : attributes) {
      // If neither of the two determining nodes is a child node and nodeType is
      // the same for both determining nodes, then an implementation-dependent
      // order between the determining nodes is returned. This order is stable
      // as long as no nodes of the same nodeType are inserted into or removed
      // from the direct container. This would be the case, for example, when
      // comparing two attributes of the same element, and inserting or removing
      // additional attributes might change the order between existing
      // attributes.
      if (attr1->GetQualifiedName() == attr.GetName()) {
        return kDocumentPositionImplementationSpecific |
               kDocumentPositionFollowing;
      }
      if (attr2->GetQualifiedName() == attr.GetName()) {
        return kDocumentPositionImplementationSpecific |
               kDocumentPositionPreceding;
      }
    }

    NOTREACHED();
  }

  // If one node is in the document and the other is not, we must be
  // disconnected.  If the nodes have different owning documents, they must be
  // disconnected.  Note that we avoid comparing Attr nodes here, since they
  // return false from isConnected() all the time (which seems like a bug).
  if (start1->isConnected() != start2->isConnected() ||
      (treatment == kTreatShadowTreesAsDisconnected &&
       start1->GetTreeScope() != start2->GetTreeScope())) {
    uint16_t direction = (this > other_node) ? kDocumentPositionPreceding
                                             : kDocumentPositionFollowing;
    return kDocumentPositionDisconnected |
           kDocumentPositionImplementationSpecific | direction;
  }

  // We need to find a common ancestor container, and then compare the indices
  // of the two immediate children.
  const Node* current;
  for (current = start1; current; current = current->ParentOrShadowHostNode()) {
    chain1.push_back(current);
  }
  for (current = start2; current; current = current->ParentOrShadowHostNode()) {
    chain2.push_back(current);
  }

  unsigned index1 = chain1.size();
  unsigned index2 = chain2.size();

  // If the two elements don't have a common root, they're not in the same tree.
  if (chain1[index1 - 1] != chain2[index2 - 1]) {
    uint16_t direction = (this > other_node) ? kDocumentPositionPreceding
                                             : kDocumentPositionFollowing;
    return kDocumentPositionDisconnected |
           kDocumentPositionImplementationSpecific | direction;
  }

  unsigned connection = start1->GetTreeScope() != start2->GetTreeScope()
                            ? kDocumentPositionDisconnected |
                                  kDocumentPositionImplementationSpecific
                            : 0;

  // Walk the two chains backwards and look for the first difference.
  for (unsigned i = std::min(index1, index2); i; --i) {
    const Node* child1 = chain1[--index1];
    const Node* child2 = chain2[--index2];
    if (child1 != child2) {
      // If one of the children is an attribute, it wins.
      if (child1->getNodeType() == kAttributeNode) {
        return kDocumentPositionFollowing | connection;
      }
      if (child2->getNodeType() == kAttributeNode) {
        return kDocumentPositionPreceding | connection;
      }

      // If one of the children is a shadow root,
      if (child1->IsShadowRoot() || child2->IsShadowRoot()) {
        if (!child2->IsShadowRoot()) {
          return Node::kDocumentPositionFollowing | connection;
        }
        if (!child1->IsShadowRoot()) {
          return Node::kDocumentPositionPreceding | connection;
        }

        return Node::kDocumentPositionPreceding | connection;
      }

      if (!child2->PseudoAwareNextSibling()) {
        return kDocumentPositionFollowing | connection;
      }
      if (!child1->PseudoAwareNextSibling()) {
        return kDocumentPositionPreceding | connection;
      }

      // Otherwise we need to see which node occurs first.  Crawl backwards from
      // child2 looking for child1.
      for (const Node* child = child2->PseudoAwarePreviousSibling(); child;
           child = child->PseudoAwarePreviousSibling()) {
        if (child == child1) {
          return kDocumentPositionFollowing | connection;
        }
      }
      return kDocumentPositionPreceding | connection;
    }
  }

  // There was no difference between the two parent chains, i.e., one was a
  // subset of the other.  The shorter chain is the ancestor.
  return index1 < index2 ? kDocumentPositionFollowing |
                               kDocumentPositionContainedBy | connection
                         : kDocumentPositionPreceding |
                               kDocumentPositionContains | connection;
}

void Node::InvalidateIfHasEffectiveAppearance() const {
  auto* layout_object = GetLayoutObject();
  if (!layout_object) {
    return;
  }

  if (!layout_object->Style().HasEffectiveAppearance()) {
    return;
  }

  layout_object->SetSubtreeShouldDoFullPaintInvalidation();
}

Node::InsertionNotificationRequest Node::InsertedInto(
    ContainerNode& insertion_point) {
  DCHECK(!ChildNeedsStyleInvalidation());
  DCHECK(!NeedsStyleInvalidation());
  DCHECK(insertion_point.isConnected() || insertion_point.IsInShadowTree() ||
         IsContainerNode());
  if (insertion_point.isConnected() && !isConnected()) {
    SetFlag(kIsConnectedFlag);
#if DCHECK_IS_ON()
    insertion_point.GetDocument().IncrementNodeCount();
#endif
  }
  if (auto* cache = GetDocument().ExistingAXObjectCache()) {
    cache->NodeIsConnected(this);
  }

  return kInsertionDone;
}

void Node::RestoreConnectedFlagForAtomicMove() {
  DCHECK(GetDocument().StatePreservingAtomicMoveInProgress());
  if (!isConnected()) {
    SetFlag(kIsConnectedFlag);
#if DCHECK_IS_ON()
    GetDocument().IncrementNodeCount();
#endif
  }
}

void Node::MovedFrom(ContainerNode& old_parent) {}

void Node::RemovedFrom(ContainerNode& insertion_point) {
  DCHECK(IsContainerNode() || IsInTreeScope());
  if (insertion_point.isConnected()) {
    // Don't clear the layout/style flags on `moveBefore`, so that the layout is
    // recomputed and reattached on the next style recalc.
    if (!IsInAtomicMoveSubtree()) {
      ClearNeedsStyleRecalc();
      ClearChildNeedsStyleRecalc();
      ClearNeedsStyleInvalidation();
      ClearChildNeedsStyleInvalidation();
    }
    ClearFlag(kIsConnectedFlag);
#if DCHECK_IS_ON()
    insertion_point.GetDocument().DecrementNodeCount();
#endif
  }
  if (auto* cache = GetDocument().ExistingAXObjectCache()) {
    cache->Remove(this);
  }
}

String Node::DebugName() const {
  StringBuilder name;
  name.Append(nodeName());
  if (const auto* pseudo = DynamicTo<PseudoElement>(this);
      pseudo && !pseudo->GetPseudoArgument().IsNull()) {
    name.Append("(");
    name.Append(pseudo->GetPseudoArgument());
    name.Append(")");
  } else if (const auto* this_element = DynamicTo<Element>(this)) {
    if (this_element->HasID()) {
      name.Append(" id=\'");
      name.Append(this_element->GetIdAttribute());
      name.Append('\'');
    }

    if (this_element->HasClass()) {
      name.Append(" class=\'");
      for (wtf_size_t i = 0; i < this_element->ClassNames().size(); ++i) {
        if (i > 0) {
          name.Append(' ');
        }
        name.Append(this_element->ClassNames()[i]);
      }
      name.Append('\'');
    }
  }
  return name.ReleaseString();
}

static void DumpAttributeDesc(const Node& node,
                              const QualifiedName& name,
                              StringBuilder& builder) {
  auto* element = DynamicTo<Element>(node);
  if (!element) {
    return;
  }
  const AtomicString& value = element->getAttribute(name);
  if (value.empty()) {
    return;
  }
  builder.Append(' ');
  builder.Append(name.ToString());
  builder.Append("=");
  builder.Append(String(value).EncodeForDebugging());
}

std::ostream& operator<<(std::ostream& ostream, const Node& node) {
  return ostream << node.ToString().Utf8();
}

std::ostream& operator<<(std::ostream& ostream, const Node* node) {
  if (!node) {
    return ostream << "null";
  }
  return ostream << *node;
}

String Node::ToString() const {
  if (getNodeType() == Node::kProcessingInstructionNode) {
    return StrCat({"?", nodeName()});
  }
  if (auto* shadow_root = DynamicTo<ShadowRoot>(this)) {
    // nodeName of ShadowRoot is #document-fragment.  It's confused with
    // DocumentFragment.
    std::stringstream shadow_root_type;
    shadow_root_type << shadow_root->GetMode();
    String shadow_root_type_str(shadow_root_type.str().c_str());
    return StrCat({"#shadow-root(", shadow_root_type_str, ")"});
  }
  if (IsDocumentTypeNode()) {
    return StrCat({"DOCTYPE ", nodeName()});
  }

  StringBuilder builder;
  builder.Append(nodeName());
  if (IsTextNode()) {
    builder.Append(" ");
    builder.Append(nodeValue().EncodeForDebugging());
    return builder.ReleaseString();
  } else if (const auto* pseudo = DynamicTo<PseudoElement>(this);
             pseudo && !pseudo->GetPseudoArgument().IsNull()) {
    builder.Append("(");
    builder.Append(pseudo->GetPseudoArgument());
    builder.Append(")");
  } else if (const auto* element = DynamicTo<Element>(this)) {
    const AtomicString& pseudo_id = element->ShadowPseudoId();
    if (!pseudo_id.empty()) {
      builder.Append(" ::");
      builder.Append(pseudo_id);
    }
    DumpAttributeDesc(*this, html_names::kIdAttr, builder);
    DumpAttributeDesc(*this, html_names::kClassAttr, builder);
    DumpAttributeDesc(*this, html_names::kStyleAttr, builder);
  }
#if DCHECK_IS_ON()
  if (!SlotAssignmentRecalcForbiddenScope::IsForbidden() &&
      !SlotAssignmentRecalcInProgressScope::IsActive() && IsEditable(*this)) {
    builder.Append(" (editable)");
  }
#else
  if (IsEditable(*this)) {
    builder.Append(" (editable)");
  }
#endif
  if (GetDocument().FocusedElement() == this) {
    builder.Append(" (focused)");
  }
  return builder.ReleaseString();
}

#if DCHECK_IS_ON()

String Node::ToTreeStringForThis() const {
  return ToMarkedTreeString(this, "*");
}

String Node::ToFlatTreeStringForThis() const {
  return ToMarkedFlatTreeString(this, "*");
}

void Node::PrintNodePathTo(std::ostream& stream) const {
  HeapVector<Member<const Node>, 16> chain;
  const Node* parent_node = this;
  while (parent_node->ParentOrShadowHostNode()) {
    chain.push_back(parent_node);
    parent_node = parent_node->ParentOrShadowHostNode();
  }
  for (unsigned index = chain.size(); index > 0; --index) {
    const Node* node = chain[index - 1];
    if (node->IsShadowRoot()) {
      stream << "/#shadow-root";
      continue;
    }

    switch (node->getNodeType()) {
      case kElementNode: {
        stream << "/" << node->nodeName().Utf8();

        const auto* element = To<Element>(node);
        const AtomicString& idattr = element->GetIdAttribute();
        bool has_id_attr = !idattr.IsNull() && !idattr.empty();
        if (node->previousSibling() || node->nextSibling()) {
          int count = 0;
          for (const Node* previous = node->previousSibling(); previous;
               previous = previous->previousSibling()) {
            if (previous->nodeName() == node->nodeName()) {
              ++count;
            }
          }
          if (has_id_attr) {
            stream << "[@id=\"" << idattr.Utf8()
                   << "\" and position()=" << count << "]";
          } else {
            stream << "[" << count << "]";
          }
        } else if (has_id_attr) {
          stream << "[@id=\"" << idattr.Utf8() << "\"]";
        }
        break;
      }
      case kTextNode:
        stream << "/text()";
        break;
      case kAttributeNode:
        stream << "/@" << node->nodeName().Utf8();
        break;
      default:
        break;
    }
  }
}

static void AppendMarkedTree(const String& base_indent,
                             const Node* root_node,
                             const Node* marked_node1,
                             const char* marked_label1,
                             const Node* marked_node2,
                             const char* marked_label2,
                             StringBuilder& builder) {
  for (const Node& node : NodeTraversal::InclusiveDescendantsOf(*root_node)) {
    StringBuilder indent;
    if (node == marked_node1) {
      indent.Append(marked_label1);
    }
    if (node == marked_node2) {
      indent.Append(marked_label2);
    }
    indent.Append(base_indent);
    for (const Node* tmp_node = &node; tmp_node && tmp_node != root_node;
         tmp_node = tmp_node->ParentOrShadowHostNode()) {
      indent.Append('\t');
    }
    builder.Append(indent);
    builder.Append(node.ToString());
    builder.Append("\n");
    indent.Append('\t');

    String indent_string = indent.ReleaseString();

    if (const auto* element = DynamicTo<Element>(node)) {
      if (Element* pseudo =
              element->GetPseudoElement(kPseudoIdScrollMarkerGroupBefore)) {
        AppendMarkedTree(indent_string, pseudo, marked_node1, marked_label1,
                         marked_node2, marked_label2, builder);
      }
      if (Element* pseudo = element->GetPseudoElement(kPseudoIdMarker)) {
        AppendMarkedTree(indent_string, pseudo, marked_node1, marked_label1,
                         marked_node2, marked_label2, builder);
      }
      if (const ColumnPseudoElementsVector* column_pseudo_elements =
              element->GetColumnPseudoElements()) {
        for (const ColumnPseudoElement* pseudo : *column_pseudo_elements) {
          AppendMarkedTree(indent_string, pseudo, marked_node1, marked_label1,
                           marked_node2, marked_label2, builder);
        }
      }
      if (Element* pseudo = element->GetPseudoElement(kPseudoIdScrollMarker)) {
        AppendMarkedTree(indent_string, pseudo, marked_node1, marked_label1,
                         marked_node2, marked_label2, builder);
      }
      if (Element* pseudo = element->GetPseudoElement(kPseudoIdCheckMark)) {
        AppendMarkedTree(indent_string, pseudo, marked_node1, marked_label1,
                         marked_node2, marked_label2, builder);
      }
      if (Element* pseudo = element->GetPseudoElement(kPseudoIdBefore)) {
        AppendMarkedTree(indent_string, pseudo, marked_node1, marked_label1,
                         marked_node2, marked_label2, builder);
      }
      if (Element* pseudo = element->GetPseudoElement(kPseudoIdAfter)) {
        AppendMarkedTree(indent_string, pseudo, marked_node1, marked_label1,
                         marked_node2, marked_label2, builder);
      }
      if (Element* pseudo = element->GetPseudoElement(kPseudoIdExpandIcon)) {
        AppendMarkedTree(indent_string, pseudo, marked_node1, marked_label1,
                         marked_node2, marked_label2, builder);
      }
      if (Element* pseudo = element->GetPseudoElement(kPseudoIdPickerIcon)) {
        AppendMarkedTree(indent_string, pseudo, marked_node1, marked_label1,
                         marked_node2, marked_label2, builder);
      }
      if (Element* pseudo =
              element->GetPseudoElement(kPseudoIdInterestButton)) {
        AppendMarkedTree(indent_string, pseudo, marked_node1, marked_label1,
                         marked_node2, marked_label2, builder);
      }
      if (Element* pseudo =
              element->GetPseudoElement(kPseudoIdScrollMarkerGroupAfter)) {
        AppendMarkedTree(indent_string, pseudo, marked_node1, marked_label1,
                         marked_node2, marked_label2, builder);
      }
      if (Element* pseudo = element->GetPseudoElement(kPseudoIdFirstLetter)) {
        AppendMarkedTree(indent_string, pseudo, marked_node1, marked_label1,
                         marked_node2, marked_label2, builder);
      }
      if (Element* pseudo = element->GetPseudoElement(kPseudoIdBackdrop)) {
        AppendMarkedTree(indent_string, pseudo, marked_node1, marked_label1,
                         marked_node2, marked_label2, builder);
      }
      if (Element* pseudo = element->GetPseudoElement(kPseudoIdSkeleton)) {
        AppendMarkedTree(indent_string, pseudo, marked_node1, marked_label1,
                         marked_node2, marked_label2, builder);
      }
    }

    if (ShadowRoot* shadow_root = node.GetShadowRoot()) {
      AppendMarkedTree(indent_string, shadow_root, marked_node1, marked_label1,
                       marked_node2, marked_label2, builder);
    }
  }
}

static void AppendMarkedFlatTree(const String& base_indent,
                                 const Node* root_node,
                                 const Node* marked_node1,
                                 const char* marked_label1,
                                 const Node* marked_node2,
                                 const char* marked_label2,
                                 StringBuilder& builder) {
  for (const Node* node = root_node; node;
       node = FlatTreeTraversal::NextSibling(*node)) {
    StringBuilder indent;
    if (node == marked_node1) {
      indent.Append(marked_label1);
    }
    if (node == marked_node2) {
      indent.Append(marked_label2);
    }
    indent.Append(base_indent);
    builder.Append(indent);
    builder.Append(node->ToString());
    builder.Append("\n");
    indent.Append('\t');

    if (Node* child = FlatTreeTraversal::FirstChild(*node)) {
      AppendMarkedFlatTree(indent.ReleaseString(), child, marked_node1,
                           marked_label1, marked_node2, marked_label2, builder);
    }
  }
}

String Node::ToMarkedTreeString(const Node* marked_node1,
                                const char* marked_label1,
                                const Node* marked_node2,
                                const char* marked_label2) const {
  const Node* root_node;
  const Node* node = this;
  while (node->ParentOrShadowHostNode() && !IsA<HTMLBodyElement>(*node)) {
    node = node->ParentOrShadowHostNode();
  }
  root_node = node;

  StringBuilder builder;
  String starting_indent;
  AppendMarkedTree(starting_indent, root_node, marked_node1, marked_label1,
                   marked_node2, marked_label2, builder);
  return builder.ReleaseString();
}

String Node::ToMarkedFlatTreeString(const Node* marked_node1,
                                    const char* marked_label1,
                                    const Node* marked_node2,
                                    const char* marked_label2) const {
  const Node* root_node;
  const Node* node = this;
  while (node->ParentOrShadowHostNode() && !IsA<HTMLBodyElement>(*node)) {
    node = node->ParentOrShadowHostNode();
  }
  root_node = node;

  StringBuilder builder;
  String starting_indent;
  AppendMarkedFlatTree(starting_indent, root_node, marked_node1, marked_label1,
                       marked_node2, marked_label2, builder);
  return builder.ReleaseString();
}

static ContainerNode* ParentOrShadowHostOrFrameOwner(const Node* node) {
  ContainerNode* parent = node->ParentOrShadowHostNode();
  if (!parent && node->GetDocument().GetFrame()) {
    parent = node->GetDocument().GetFrame()->DeprecatedLocalOwner();
  }
  return parent;
}

static void PrintSubTreeAcrossFrame(const Node* node,
                                    const Node* marked_node,
                                    const String& indent,
                                    std::ostream& stream) {
  if (node == marked_node) {
    stream << "*";
  }
  stream << indent.Utf8() << *node << "\n";
  if (auto* frame_owner_element = DynamicTo<HTMLFrameOwnerElement>(node)) {
    PrintSubTreeAcrossFrame(frame_owner_element->contentDocument(), marked_node,
                            StrCat({indent, "\t"}), stream);
  }
  if (ShadowRoot* shadow_root = node->GetShadowRoot()) {
    PrintSubTreeAcrossFrame(shadow_root, marked_node, StrCat({indent, "\t"}),
                            stream);
  }
  for (const Node* child = node->firstChild(); child;
       child = child->nextSibling()) {
    PrintSubTreeAcrossFrame(child, marked_node, StrCat({indent, "\t"}), stream);
  }
}

void Node::ShowTreeForThisAcrossFrame() const {
  const Node* root_node = this;
  while (ParentOrShadowHostOrFrameOwner(root_node)) {
    root_node = ParentOrShadowHostOrFrameOwner(root_node);
  }
  std::stringstream stream;
  PrintSubTreeAcrossFrame(root_node, this, "", stream);
  LOG(INFO) << "\n" << stream.str();
}

#endif

// --------

Element* Node::EnclosingLinkEventParentOrSelf() const {
  // https://crbug.com/784492
  DCHECK(this);

  for (const Node* node = this; node; node = FlatTreeTraversal::Parent(*node)) {
    // For imagemaps, the enclosing link node is the associated area element not
    // the image itself.  So we don't let images be the enclosingLinkNode, even
    // though isLink sometimes returns true for them.
    if (node->IsLink() && !IsA<HTMLImageElement>(*node)) {
      // Casting to Element is safe because only HTMLAnchorElement,
      // HTMLImageElement and SVGAElement can return true for isLink().
      return To<Element>(const_cast<Node*>(node));
    }
  }

  return nullptr;
}

const AtomicString& Node::InterfaceName() const {
  return event_target_names::kNode;
}

ExecutionContext* Node::GetExecutionContext() const {
  return GetDocument().GetExecutionContext();
}

void Node::WillMoveToNewDocument(Document& new_document) {
  Document& old_document = GetDocument();
  DCHECK_NE(&old_document, &new_document);

  // A disconnected <input> can have an open popup via showPicker() that is not
  // closed by RemovedFrom() or DetachLayoutTree(). Close it here rather than in
  // HTMLInputElement::DidMoveToNewDocument() so popup teardown (such as
  // AXObjectCache cleanup) runs while GetDocument() is still `old_document`.
  if (auto* input = DynamicTo<HTMLInputElement>(this)) {
    input->ClosePopupView();
  }

  // In rare situations, this node may be the focused element of the old
  // document. In this case, we need to clear the focused element of the old
  // document, and since we are currently in an event forbidden scope, we can't
  // fire the blur event.
  if (old_document.FocusedElement() == this) {
    FocusParams params(SelectionBehaviorOnFocus::kNone,
                       mojom::blink::FocusType::kNone, nullptr);
    params.blur_event_behavior = BlurEventBehavior::kDropWhenRemoving;
    old_document.SetFocusedElement(nullptr, params);
  }

  const LocalFrame* old_frame = old_document.GetFrame();
  const LocalFrame* new_frame = new_document.GetFrame();
  const bool moving_from_connected_local_root_to_different_local_root =
      old_frame && (!new_frame || &old_frame->LocalFrameRoot() !=
                                      &new_frame->LocalFrameRoot());
  if (moving_from_connected_local_root_to_different_local_root) {
    old_frame->GetEventHandlerRegistry().DidMoveOutOfLocalRoot(*this);
  }

  if (!old_document.GetPage() ||
      old_document.GetPage() == new_document.GetPage()) {
    return;
  }

  if (auto* this_element = DynamicTo<Element>(this)) {
    StylePropertyMapReadOnly* computed_style_map_item =
        old_document.RemoveComputedStyleMapItem(this_element);
    if (computed_style_map_item) {
      new_document.AddComputedStyleMapItem(this_element,
                                           computed_style_map_item);
    }
  }
}

void Node::DidMoveToNewDocument(Document& old_document) {
  TreeScopeAdopter::EnsureDidMoveToNewDocumentWasCalled(old_document);
  DCHECK_NE(&GetDocument(), &old_document);

  if (auto* text_node = DynamicTo<Text>(this)) {
    old_document.Markers().RemoveMarkersForNode(*text_node);
  }
}

void Node::AddedEventListener(const AtomicString& event_type,
                              RegisteredEventListener& registered_listener) {
  EventTarget::AddedEventListener(event_type, registered_listener);
  GetDocument().AddListenerTypeIfNeeded(event_type, *this);
  GetDocument().DidAddEventListeners(/*count*/ 1);
  if (registered_listener.Capture() &&
      RuntimeEnabledFeatures::SkipEventCaptureEnabled()) {
    GetDocument().SetHasCaptureListener();
  }
  if (auto* frame = GetDocument().GetFrame()) {
    frame->GetEventHandlerRegistry().DidAddEventHandler(
        *this, event_type, registered_listener.Passive());
    // We need to track the existence of the visibilitychange event listeners to
    // enable/disable sudden terminations.
    if (IsDocumentNode() && event_type == event_type_names::kVisibilitychange) {
      frame->AddedSuddenTerminationDisablerListener(*this, event_type);
    }
  }
  if (AXObjectCache* cache = GetDocument().ExistingAXObjectCache()) {
    cache->HandleEventListenerAdded(*this, event_type);
  }
}

void Node::RemovedEventListener(
    const AtomicString& event_type,
    const RegisteredEventListener& registered_listener) {
  EventTarget::RemovedEventListener(event_type, registered_listener);
  GetDocument().DidRemoveEventListeners(/*count*/ 1);
  // FIXME: Notify Document that the listener has vanished. We need to keep
  // track of a number of listeners for each type, not just a bool - see
  // https://bugs.webkit.org/show_bug.cgi?id=33861
  if (auto* frame = GetDocument().GetFrame()) {
    frame->GetEventHandlerRegistry().DidRemoveEventHandler(
        *this, event_type, registered_listener.Passive());
  }
  if (AXObjectCache* cache = GetDocument().ExistingAXObjectCache()) {
    cache->HandleEventListenerRemoved(*this, event_type);
  }
}

void Node::RemoveAllEventListeners() {
  Vector<AtomicString> event_types = EventTypes();
  Document& document = GetDocument();
  if (HasEventListeners()) {
    GetEventTargetData()->event_listener_map.ForAllEventListenerTypes(
        [&document](const AtomicString& event_type, uint32_t count) {
          document.DidRemoveEventListeners(count);
        });

    if (document.GetPage()) {
      document.GetFrame()->GetEventHandlerRegistry().DidRemoveAllEventHandlers(
          *this);
    }
  }
  EventTarget::RemoveAllEventListeners();
  if (AXObjectCache* cache = document.ExistingAXObjectCache()) {
    for (const AtomicString& event_type : event_types) {
      cache->HandleEventListenerRemoved(*this, event_type);
    }
  }
}

void Node::RemoveAllEventListenersRecursively() {
  ScriptForbiddenScope forbid_script_during_raw_iteration;
  for (Node& node : NodeTraversal::StartsAt(*this)) {
    node.RemoveAllEventListeners();
    if (ShadowRoot* root = node.GetShadowRoot()) {
      root->RemoveAllEventListenersRecursively();
    }
  }
}

void Node::MoveEventListenersToNewDocument(Document& old_document,
                                           Document& new_document) {
  DCHECK_EQ(&new_document, &GetDocument());
  if (const EventTargetData* event_target_data = GetEventTargetData()) {
    const EventListenerMap& listener_map =
        event_target_data->event_listener_map;
    if (!listener_map.IsEmpty()) {
      listener_map.ForAllEventListenerTypes(
          [this, &old_document, &new_document](const AtomicString& event_type,
                                               uint32_t count) {
            old_document.DidRemoveEventListeners(count);
            new_document.AddListenerTypeIfNeeded(event_type, *this);
            new_document.DidAddEventListeners(count);
          });
    }
  }

  const LocalFrame* old_frame = old_document.GetFrame();
  const LocalFrame* new_frame = new_document.GetFrame();
  const bool moving_into_different_connected_local_root =
      new_frame && (!old_frame || &new_frame->LocalFrameRoot() !=
                                      &old_frame->LocalFrameRoot());
  if (moving_into_different_connected_local_root) {
    new_frame->GetEventHandlerRegistry().DidMoveIntoLocalRoot(*this);
  }

  // This might be faster than going through all of the event
  // listeners to see if any of them have capture set.
  if (old_document.HasCaptureListener()) {
    new_document.SetHasCaptureListener();
  }
}

const HeapVector<Member<MutationObserverRegistration>>*
Node::MutationObserverRegistry() {
  if (!data_) {
    return nullptr;
  }
  NodeMutationObserverData* data = data_->MutationObserverData();
  if (!data) {
    return nullptr;
  }
  return &data->Registry();
}

const HeapHashSet<Member<MutationObserverRegistration>>*
Node::TransientMutationObserverRegistry() {
  if (!data_) {
    return nullptr;
  }
  NodeMutationObserverData* data = data_->MutationObserverData();
  if (!data) {
    return nullptr;
  }
  return &data->TransientRegistry();
}

void Node::MoveMutationObserversToNewDocument(Document& new_document) {
  DCHECK_EQ(&new_document, &GetDocument());
  if (const HeapVector<Member<MutationObserverRegistration>>* registry =
          MutationObserverRegistry()) {
    for (const auto& registration : *registry) {
      new_document.AddMutationObserverTypes(registration->MutationTypes());
      if (registration->DeliveryOptions() &
          MutationObserver::kActiveTemplateAttributeFilter) {
        new_document.SetMayHaveActiveTemplateMutationObservers();
      }
    }
  }

  if (const HeapHashSet<Member<MutationObserverRegistration>>*
          transient_registry = TransientMutationObserverRegistry()) {
    for (const auto& registration : *transient_registry) {
      new_document.AddMutationObserverTypes(registration->MutationTypes());
      if (registration->DeliveryOptions() &
          MutationObserver::kActiveTemplateAttributeFilter) {
        new_document.SetMayHaveActiveTemplateMutationObservers();
      }
    }
  }
}

template <typename Registry>
static inline void CollectMatchingObserversForMutation(
    HeapHashMap<Member<MutationObserver>, MutationRecordDeliveryOptions>&
        observers,
    Registry* registry,
    Node& target,
    MutationType type,
    const QualifiedName* attribute_name) {
  if (!registry) {
    return;
  }

  for (const auto& registration : *registry) {
    if (registration->ShouldReceiveMutationFrom(target, type, attribute_name)) {
      MutationRecordDeliveryOptions delivery_options =
          registration->DeliveryOptions();
      HeapHashMap<Member<MutationObserver>,
                  MutationRecordDeliveryOptions>::AddResult result =
          observers.insert(&registration->Observer(), delivery_options);
      if (!result.is_new_entry) {
        result.stored_value->value |= delivery_options;
      }
    }
  }
}

void Node::GetRegisteredMutationObserversOfType(
    HeapHashMap<Member<MutationObserver>, MutationRecordDeliveryOptions>&
        observers,
    MutationType type,
    const QualifiedName* attribute_name) {
  DCHECK((type == kMutationTypeAttributes && attribute_name) ||
         !attribute_name);
  CollectMatchingObserversForMutation(observers, MutationObserverRegistry(),
                                      *this, type, attribute_name);
  CollectMatchingObserversForMutation(observers,
                                      TransientMutationObserverRegistry(),
                                      *this, type, attribute_name);
  ScriptForbiddenScope forbid_script_during_raw_iteration;
  for (Node* node = parentNode(); node; node = node->parentNode()) {
    CollectMatchingObserversForMutation(observers,
                                        node->MutationObserverRegistry(), *this,
                                        type, attribute_name);
    CollectMatchingObserversForMutation(
        observers, node->TransientMutationObserverRegistry(), *this, type,
        attribute_name);
  }
}

template <typename Registry>
static inline void CollectMatchingActiveTemplateFilter(
    const MutationObserver& observer,
    HashSet<AtomicString>& filter,
    Registry* registry,
    Node& target) {
  if (!registry) {
    return;
  }
  for (const auto& registration : *registry) {
    if (&registration->Observer() != &observer) {
      continue;
    }
    if (!(registration->DeliveryOptions() &
          MutationObserver::kActiveTemplateAttributeFilter)) {
      continue;
    }
    if (registration->RegistrationNode() != &target &&
        !registration->IsSubtree()) {
      continue;
    }
    for (const AtomicString& attr :
         registration->ActiveTemplateAttributeFilter()) {
      filter.insert(attr);
    }
  }
}

void Node::CollectActiveTemplateAttributeFilter(
    const MutationObserver& observer,
    HashSet<AtomicString>& filter) {
  CollectMatchingActiveTemplateFilter(observer, filter,
                                      MutationObserverRegistry(), *this);
  CollectMatchingActiveTemplateFilter(
      observer, filter, TransientMutationObserverRegistry(), *this);
  ScriptForbiddenScope forbid_script_during_raw_iteration;
  for (Node* node = parentNode(); node; node = node->parentNode()) {
    CollectMatchingActiveTemplateFilter(
        observer, filter, node->MutationObserverRegistry(), *this);
    CollectMatchingActiveTemplateFilter(
        observer, filter, node->TransientMutationObserverRegistry(), *this);
  }
}

void Node::RegisterMutationObserver(
    MutationObserver& observer,
    MutationObserverOptions options,
    const HashSet<AtomicString>& attribute_filter,
    const HashSet<AtomicString>& active_template_attribute_filter) {
  MutationObserverRegistration* registration = nullptr;
  auto& mutation_observer_data =
      EnsureRareData().EnsureMutationObserverData().RefreshNodeAndUnwrap(*this);
  for (const auto& item : mutation_observer_data.Registry()) {
    if (&item->Observer() == &observer) {
      registration = item.Get();
      registration->ResetObservation(options, attribute_filter,
                                     active_template_attribute_filter);
    }
  }

  if (!registration) {
    registration = MakeGarbageCollected<MutationObserverRegistration>(
        observer, this, options, attribute_filter,
        active_template_attribute_filter);
    mutation_observer_data.AddRegistration(registration);
  }

  GetDocument().AddMutationObserverTypes(registration->MutationTypes());
  if (registration->DeliveryOptions() &
      MutationObserver::kActiveTemplateAttributeFilter) {
    GetDocument().SetMayHaveActiveTemplateMutationObservers();
  }
}

void Node::UnregisterMutationObserver(
    MutationObserverRegistration* registration) {
  const HeapVector<Member<MutationObserverRegistration>>* registry =
      MutationObserverRegistry();
  DCHECK(registry);
  if (!registry) {
    return;
  }

  // FIXME: Simplify the registration/transient registration logic to make this
  // understandable by humans.  The explicit dispose() is needed to have the
  // registration object unregister itself promptly.
  registration->Dispose();
  EnsureRareData()
      .EnsureMutationObserverData()
      .RefreshNodeAndUnwrap(*this)
      .RemoveRegistration(registration);
}

void Node::RegisterTransientMutationObserver(
    MutationObserverRegistration* registration) {
  EnsureRareData()
      .EnsureMutationObserverData()
      .RefreshNodeAndUnwrap(*this)
      .AddTransientRegistration(registration);
}

void Node::UnregisterTransientMutationObserver(
    MutationObserverRegistration* registration) {
  const HeapHashSet<Member<MutationObserverRegistration>>* transient_registry =
      TransientMutationObserverRegistry();
  DCHECK(transient_registry);
  if (!transient_registry) {
    return;
  }

  EnsureRareData()
      .EnsureMutationObserverData()
      .RefreshNodeAndUnwrap(*this)
      .RemoveTransientRegistration(registration);
}

void Node::NotifyMutationObserversNodeWillDetach() {
  if (!GetDocument().MayHaveMutationObservers()) {
    return;
  }

  ScriptForbiddenScope forbid_script_during_raw_iteration;
  for (Node* node = parentNode(); node; node = node->parentNode()) {
    if (const HeapVector<Member<MutationObserverRegistration>>* registry =
            node->MutationObserverRegistry()) {
      for (const auto& registration : *registry) {
        registration->ObservedSubtreeNodeWillDetach(*this);
      }
    }

    if (const HeapHashSet<Member<MutationObserverRegistration>>*
            transient_registry = node->TransientMutationObserverRegistry()) {
      for (auto& registration : *transient_registry) {
        registration->ObservedSubtreeNodeWillDetach(*this);
      }
    }
  }
}

void Node::HandleLocalEvents(Event& event) {
  if (!GetEventTargetData()) {
    return;
  }

  FireEventListeners(event);
}

void Node::DispatchScopedEvent(Event& event) {
  event.SetTrusted(true);
  EventDispatcher::DispatchScopedEvent(*this, event);
}

DispatchEventResult Node::DispatchEventInternal(Event& event) {
  return EventDispatcher::DispatchEvent(*this, event);
}

DispatchEventResult Node::DispatchDOMActivateEvent(int detail,
                                                   Event& underlying_event) {
#if DCHECK_IS_ON()
  DCHECK(!EventDispatchForbiddenScope::IsEventDispatchForbidden());
#endif
  // Only listeners can observe DOMActivate, so don't dispatch it if there are
  // none.
  if (RuntimeEnabledFeatures::SkipDOMActivateWithoutListenersEnabled() &&
      !GetDocument().HasListenerType(Document::kDOMActivateListener)) {
    return DispatchEventResult::kNotCanceled;
  }
  UIEvent& event = *UIEvent::Create();
  // DOMActivate inherits bubbles from the underlying event to prevent
  // activation behavior of parent elements from running when it doesn't bubble.
  const bool bubbles = underlying_event.bubbles();
  event.initUIEvent(/*script_state=*/nullptr, event_type_names::kDOMActivate,
                    bubbles, true, GetDocument().domWindow(), detail);
  event.SetUnderlyingEvent(&underlying_event);
  event.SetComposed(underlying_event.composed());
  if (!isConnected()) {
    event.SetCopyEventPathFromUnderlyingEvent();
  }
  DispatchScopedEvent(event);

  // TODO(dtapuska): Dispatching scoped events shouldn't check the return
  // type because the scoped event could get put off in the delayed queue.
  return EventTarget::GetDispatchEventResult(event);
}

void Node::DispatchSimulatedClick(const Event* underlying_event,
                                  SimulatedClickCreationScope scope) {
  if (auto* element = IsElementNode() ? To<Element>(this) : parentElement()) {
    element->ActivateDisplayLockIfNeeded(
        DisplayLockActivationReason::kSimulatedClick);
  }
  EventDispatcher::DispatchSimulatedClick(*this, underlying_event, scope);
}

void Node::DefaultEventHandler(Event& event) {
#if DCHECK_IS_ON()
  if (RuntimeEnabledFeatures::CleanUpActivationBehaviorEnabled()) {
    const bool is_click =
        event.IsMouseEvent() && event.type() == event_type_names::kClick;
    const bool is_android_select_mousedown_quirk =
        event.IsMouseEvent() && event.type() == event_type_names::kMousedown &&
        IsA<HTMLSelectElement>(*this) && GetDocument().GetSettings() &&
        GetDocument().GetSettings()->GetWideViewportQuirkEnabled();
    DCHECK(event.isTrusted() || is_click || is_android_select_mousedown_quirk);
  }
#endif
  if (event.RawTarget() != this) {
    return;
  }
  const AtomicString& event_type = event.type();
  if (event_type == event_type_names::kKeydown ||
      event_type == event_type_names::kKeypress ||
      event_type == event_type_names::kKeyup) {
    if (auto* keyboard_event = DynamicTo<KeyboardEvent>(&event)) {
      if (LocalFrame* frame = GetDocument().GetFrame()) {
        frame->GetEventHandler().DefaultKeyboardEventHandler(keyboard_event);
      }
    }
  } else if (event_type == event_type_names::kClick) {
    auto* ui_event = DynamicTo<UIEvent>(event);
    int detail = ui_event ? ui_event->detail() : 0;
    // Canceling DOMActivate marks the click event as default-handled, which
    // suppresses the rest of the click event's default handling, including
    // `RunActivationBehavior()`.
    // TODO(crbug.com/563000231): Consider dropping this cancellation behavior.
    if (DispatchDOMActivateEvent(detail, event) !=
        DispatchEventResult::kNotCanceled) {
      event.SetDefaultHandled();
    }
  } else if (event_type == event_type_names::kContextmenu &&
             IsA<MouseEvent>(event)) {
    if (Page* page = GetDocument().GetPage()) {
      page->GetContextMenuController().HandleContextMenuEvent(
          To<MouseEvent>(&event));
    }
  } else if (event_type == event_type_names::kTextInput) {
    if (event.HasInterface(event_interface_names::kTextEvent)) {
      if (LocalFrame* frame = GetDocument().GetFrame()) {
        frame->GetEventHandler().DefaultTextInputEventHandler(
            To<TextEvent>(&event));
      }
    }
  } else if (RuntimeEnabledFeatures::MiddleClickAutoscrollEnabled() &&
             event_type == event_type_names::kMousedown &&
             IsA<MouseEvent>(event)) {
    auto& mouse_event = To<MouseEvent>(event);
    if (mouse_event.button() ==
        static_cast<int16_t>(WebPointerProperties::Button::kMiddle)) {
      if (EnclosingLinkEventParentOrSelf()) {
        return;
      }

      // Avoid that IsUserScrollable changes layout tree structure.
      // FIXME: We should avoid synchronous layout if possible. We can
      // remove this synchronous layout if we avoid synchronous layout in
      // LayoutTextControlSingleLine::scrollHeight
      GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kInput);

      // Avoid starting middle-click autoscroll on editable elements when
      // middle-click paste of the global selection is supported and enabled
      // (e.g. X11/Wayland primary selection paste on Linux).
      if (LocalFrame* frame = GetDocument().GetFrame()) {
        if (frame->GetEditor().Behavior().SupportsGlobalSelection() &&
            (!frame->GetSettings() ||
             frame->GetSettings()->GetMiddleClickPasteAllowed())) {
          const auto* text_control = ToTextControlOrNull(this);
          if (IsEditable(*this) ||
              (text_control && !text_control->IsDisabledOrReadOnly())) {
            return;
          }
        }
      }
      LayoutObject* layout_object = GetLayoutObject();
      while (layout_object &&
             (!layout_object->IsBox() ||
              !To<LayoutBox>(layout_object)->IsUserScrollable())) {
        if (auto* document = DynamicTo<Document>(layout_object->GetNode())) {
          Element* owner = document->LocalOwner();
          layout_object = owner ? owner->GetLayoutObject() : nullptr;
        } else {
          layout_object = layout_object->Parent();
        }
      }
      if (layout_object) {
        if (LocalFrame* frame = GetDocument().GetFrame()) {
          frame->GetEventHandler().StartMiddleClickAutoscroll(layout_object);
        }
      }
    }
  }
}

void Node::UpdateHadKeyboardEvent(const Event& event) {
  if (GetDocument().HadKeyboardEvent()) {
    return;
  }

  GetDocument().SetHadKeyboardEvent(true);

  // Changes to HadKeyboardEvent may affect :focus-visible matching,
  // ShouldHaveFocusAppearance and theme painting.
  if (GetLayoutObject()) {
    InvalidateIfHasEffectiveAppearance();

    if (auto* this_element = DynamicTo<Element>(this)) {
      this_element->FocusVisibleStateChanged();
    }
  }
}

bool Node::HasActivationBehavior() const {
  return false;
}

bool Node::WillRespondToMouseMoveEvents() const {
  if (IsDisabledFormControl(this)) {
    return false;
  }
  return HasEventListeners(event_type_names::kMousemove) ||
         HasEventListeners(event_type_names::kMouseover) ||
         HasEventListeners(event_type_names::kMouseout);
}

bool Node::WillRespondToMouseClickEvents() {
  if (IsDisabledFormControl(this)) {
    return false;
  }
  GetDocument().UpdateStyleAndLayoutTree();
  return IsEditable(*this) ||
         HasAnyEventListeners(event_util::MouseButtonEventTypes());
}

unsigned Node::ConnectedSubframeCount() const {
  return data_ ? data_->ConnectedSubframeCount() : 0;
}

void Node::IncrementConnectedSubframeCount() {
  DCHECK(IsContainerNode());
  EnsureRareData().IncrementConnectedSubframeCount();
}

void Node::DecrementConnectedSubframeCount() {
  RareData()->DecrementConnectedSubframeCount();
}

ShadowRoot* Node::GetSlotAssignmentRoot() const {
  DCHECK(!IsPseudoElement());
  ShadowRoot* root = ShadowRootOfParent();
  return (root && root->HasSlotAssignment()) ? root : nullptr;
}

HTMLSlotElement* Node::AssignedSlot() const {
  ShadowRoot* root = GetSlotAssignmentRoot();
  if (!root) {
    return nullptr;
  }

  // FlatTreeNodeData is being recomputed during pass 1 of slot assignment
  // recalc, so it must not be read then. During pass 2, every shadow root in
  // the recalc list is clean, so RecalcAssignment() below is a no-op. If this
  // is reached during pass 1 anyway, use the slow path, since FlatTreeNodeData
  // is not reliable then.
  if (SlotAssignmentRecalcInProgressScope::ReportViolationIf(
          SlotAssignmentRecalcInProgressScope::IsFlatTreeTraversalForbidden(),
          SlotAssignmentInvariant::kNoFlatTreeAccessWhileForbidden)) {
    return root->AssignedSlotFor(*this);
  }

  // Recalc assignment, if necessary, to make sure the FlatTreeNodeData is not
  // dirty. RecalcAssignment() is almost no-op if we don't need to recalc.
  root->GetSlotAssignment().RecalcAssignment();
  if (FlatTreeNodeData* data = GetFlatTreeNodeData()) {
#if DCHECK_IS_ON()
    // User agent shadow slot assignment (FindSlotInUserAgentShadow()) will
    // re-check the DOM tree, and if we're in the process of removing nodes
    // from the tree, there could be a mismatch here.
    if (root->IsNamedSlotting()) {
      DCHECK_EQ(root->AssignedSlotFor(*this), data->AssignedSlot())
          << "Assigned slot mismatch for node " << this;
    }
#endif
    return data->AssignedSlot();
  }
  return nullptr;
}

// Used when assignment recalc is forbidden, i.e., DetachLayoutTree().
// Returned assignedSlot is not guaranteed up to date (see "Stale accessors" in
// slot_assignment.h). It is accurate during pass 2 of slot assignment recalc.
HTMLSlotElement* Node::AssignedSlotWithoutRecalc() const {
  ShadowRoot* root = GetSlotAssignmentRoot();
  if (!root) {
    return nullptr;
  }

  if (FlatTreeNodeData* data = GetFlatTreeNodeData()) {
    HTMLSlotElement* slot = data->AssignedSlot();
    if (slot && slot->SupportsAssignment() &&
        slot->ContainingShadowRoot() == root) {
      return slot;
    }
  }

  return nullptr;
}

HTMLSlotElement* Node::assignedSlotForBinding() {
  // assignedSlot doesn't need to recalc slot assignment.
  if (ShadowRoot* root = ShadowRootOfParent()) {
    if (root->GetMode() == ShadowRootMode::kOpen) {
      return root->AssignedSlotFor(*this);
    }
  }
  return nullptr;
}

void Node::SetHasFocusWithin(bool flag) {
  GetDocument().UserActionElements().SetHasFocusWithin(this, flag);
}

void Node::SetDragged(bool flag) {
  GetDocument().UserActionElements().SetDragged(this, flag);
}

bool Node::IsUserActionElementActive() const {
  DCHECK(IsUserActionElement());
  return GetDocument().UserActionElements().IsActive(this);
}

bool Node::IsUserActionElementInActiveChain() const {
  DCHECK(IsUserActionElement());
  return GetDocument().UserActionElements().IsInActiveChain(this);
}

bool Node::IsUserActionElementDragged() const {
  DCHECK(IsUserActionElement());
  return GetDocument().UserActionElements().IsDragged(this);
}

bool Node::IsUserActionElementHovered() const {
  DCHECK(IsUserActionElement());
  return GetDocument().UserActionElements().IsHovered(this);
}

bool Node::IsUserActionElementFocused() const {
  DCHECK(IsUserActionElement());
  return GetDocument().UserActionElements().IsFocused(this);
}

bool Node::IsUserActionElementHasFocusWithin() const {
  DCHECK(IsUserActionElement());
  return GetDocument().UserActionElements().HasFocusWithin(this);
}

void Node::SetCustomElementState(CustomElementState new_state) {
  CustomElementState old_state = GetCustomElementState();

  switch (new_state) {
    case CustomElementState::kUncustomized:
      NOTREACHED();  // Everything starts in this state

    case CustomElementState::kUndefined:
      DCHECK_EQ(CustomElementState::kUncustomized, old_state);
      break;

    case CustomElementState::kCustom:
      DCHECK(old_state == CustomElementState::kUndefined ||
             old_state == CustomElementState::kFailed ||
             old_state == CustomElementState::kPreCustomized);
      break;

    case CustomElementState::kFailed:
      DCHECK_NE(CustomElementState::kFailed, old_state);
      break;

    case CustomElementState::kPreCustomized:
      DCHECK_EQ(CustomElementState::kFailed, old_state);
      break;
  }

  DCHECK(IsHTMLElement());

  auto* element = To<Element>(this);
  bool was_defined = element->IsDefined();

  node_flags_ = (node_flags_ & ~kCustomElementStateMask) |
                static_cast<NodeFlags>(new_state);
  DCHECK(new_state == GetCustomElementState());

  if (element->IsDefined() != was_defined) {
    element->PseudoStateChanged(CSSSelector::kPseudoDefined);
  }
}

void Node::CheckSlotChange(SlotChangeType slot_change_type) {
  // Common check logic is used in both cases, "after inserted" and "before
  // removed". This function calls DidSlotChange() on the appropriate nodes,
  // e.g. the assigned slot for this node, or the parent slot for a slot's
  // fallback content.

  // Relevant DOM Standard:
  // https://dom.spec.whatwg.org/#concept-node-insert
  // https://dom.spec.whatwg.org/#concept-node-remove

  // This function is usually called while DOM Mutation is still in-progress.
  // For "after inserted" case, we assume that a parent and a child have been
  // already connected. For "before removed" case, we assume that a parent and a
  // child have not been disconnected yet.

  if (!IsSlotable()) {
    return;
  }

  if (ShadowRoot* root = ShadowRootOfParent()) {
    // A shadow host's child can be assigned to a slot in the host's shadow
    // tree.

    // Although DOM Standard requires "assign a slot for node / run assign
    // slotables" at this timing, we skip it as an optimization.
    if (HTMLSlotElement* slot = root->AssignedSlotFor(*this)) {
      slot->DidSlotChange(slot_change_type);
    }
  } else if (IsInShadowTree()) {
    // Checking for fallback content if the node is in a shadow tree.
    if (auto* parent_slot = DynamicTo<HTMLSlotElement>(parentElement())) {
      // The parent_slot's assigned nodes might not be calculated because they
      // are lazy evaluated later in RecalcAssignment(), so we have to check
      // here. Also, parent_slot may have already been removed, if this was the
      // removal of nested slots, e.g.
      //   <slot name=parent-slot><slot name=this-slot>fallback</slot></slot>.
      // In that case, parent-slot has already been removed, so parent_slot->
      // SupportsAssignment() is false, but this-slot is still in the process
      // of being removed, so IsInShadowTree() is still true.
      if (parent_slot->SupportsAssignment() &&
          !parent_slot->HasAssignedNodesSlow()) {
        parent_slot->DidSlotChange(slot_change_type);
      }
    }
  }
}

bool Node::IsEffectiveRootScroller() const {
  return GetLayoutObject() && GetLayoutObject()->IsEffectiveRootScroller();
}

LayoutBox* Node::AutoscrollBox() {
  return nullptr;
}

void Node::StopAutoscroll() {}

WebPluginContainerImpl* Node::GetWebPluginContainer() const {
  if (!IsA<HTMLObjectElement>(this) && !IsA<HTMLEmbedElement>(this)) {
    return nullptr;
  }

  if (auto* embedded = DynamicTo<LayoutEmbeddedContent>(GetLayoutObject())) {
    return embedded->Plugin();
  }
  return nullptr;
}

bool Node::HasMediaControlAncestor() const {
  const Node* current = this;

  while (current) {
    if (current->IsMediaControls() || current->IsMediaControlElement()) {
      return true;
    }

    if (current->IsShadowRoot()) {
      current = current->OwnerShadowHost();
    } else {
      current = current->ParentOrShadowHostElement();
    }
  }

  return false;
}

void Node::ParentSlotChanged() {
  if (!isConnected()) {
    return;
  }
  DCHECK(IsSlotable());
  DCHECK(IsShadowHost(parentNode()) || IsA<HTMLSlotElement>(parentNode()));
  if (InActiveDocument() &&
      (GetLayoutObject() ||
       (IsElementNode() && To<Element>(this)->GetComputedStyle())) &&
      RuntimeEnabledFeatures::MoveBeforeEagerDetachLayoutTreeEnabled()) {
    // Slot reassignment moves this node to a new flat-tree parent while
    // preserving ComputedStyle and element state (the same layout pattern as
    // moveBefore()), so eagerly detach its old layout tree with kAtomicMove.
    StyleEngine& engine = GetDocument().GetStyleEngine();
    StyleEngine::DetachLayoutTreeScope detach_scope(engine);
    DetachLayoutTree(DetachReason::kAtomicMove);
    CHECK(!GetLayoutObject());
  }
  FlatTreeParentChanged();
}

namespace {

bool NeedsSubtreeRecalcForFlatTreeParentChange(const ComputedStyle& child_style,
                                               const Element& new_parent) {
  const ComputedStyle& parent_style = new_parent.ComputedStyleRef();
  switch (child_style.Display()) {
    case EDisplay::kContents:
      // display:contents generates no box, so parent blockification,
      // inlinification, z-index, and drawable-canvas flags pass through to
      // descendants.
      return child_style.IsInBlockifyingDisplay() !=
                 parent_style.BlockifiesChildren() ||
             child_style.IsInInlinifyingDisplay() !=
                 parent_style.InlinifiesChildren() ||
             child_style.IsInZIndexAllowingDisplay() !=
                 parent_style.AllowsZIndexOnChildren() ||
             child_style.IsContentDrawableCanvasChild() !=
                 (parent_style.Display() == EDisplay::kContents &&
                  parent_style.IsContentDrawableCanvasChild());
    case EDisplay::kInline:
    case EDisplay::kInlineListItem:
      // Inline flow boxes recursively inlinify in-flow descendants, unlike
      // atomic inlines (e.g. inline-block); see
      // ComputedStyle::InlinifiesChildren().
      return child_style.IsInInlinifyingDisplay() !=
             parent_style.InlinifiesChildren();
    default:
      // Other display types create their own box, so parent display flags do
      // not affect descendants.
      return false;
  }
}

}  // namespace

void Node::FlatTreeParentChanged() {
  DCHECK(isConnected());
  if (Element* element = DynamicTo<Element>(this)) {
    element->DetachOverscroll();
  }
  const ComputedStyle* style =
      IsElementNode() ? To<Element>(this)->GetComputedStyle() : nullptr;
  const bool had_style_or_layout = IsDirtyForStyleRecalc() ||
                                   ChildNeedsStyleRecalc() || style ||
                                   GetLayoutObject();
  const bool skip_marking_style_dirty = ShouldSkipMarkingStyleDirty();
  if (skip_marking_style_dirty) {
    // If we should not mark the node dirty in the new flat tree position,
    // detach to make sure all computes styles, layout objects, and dirty
    // flags are cleared.
    if (had_style_or_layout) {
      StyleEngine& engine = GetDocument().GetStyleEngine();
      StyleEngine::DetachLayoutTreeScope detach_scope(engine);
      DetachLayoutTree();
      engine.FlatTreePositionChanged(*this);
    }
  } else {
    // The node changed the flat tree position by being slotted to a new slot or
    // slotted for the first time. We need to recalc style since the inheritance
    // parent may have changed.
    if (NeedsStyleRecalc()) {
      // The ancestor chain may have changed. We need to make sure that the
      // child-dirty flags are updated, but the SetNeedsStyleRecalc() call below
      // will skip MarkAncestorsWithChildNeedsStyleRecalc() if the node was
      // already dirty.
      MarkAncestorsWithChildNeedsStyleRecalc();
    }
    // We retain the ComputedStyles for elements moved with moveBefore(), but
    // need to invalidate all styles in the subtree since any element in the
    // subtree may have styles changed via e.g. selector matching changes or
    // @container query changes. Also, DynamicRestyleFlags potentially need
    // updating, which happens during style recalc.
    StyleChangeType change_type = kLocalStyleChange;
    if (IsInAtomicMoveSubtree() ||
        (style && NeedsSubtreeRecalcForFlatTreeParentChange(
                      *style, *GetStyleRecalcParent()))) {
      change_type = kSubtreeStyleChange;
    }
    SetNeedsStyleRecalc(change_type, StyleChangeReasonForTracing::Create(
                                         style_change_reason::kFlatTreeChange));
    // We also need to force a layout tree re-attach since the layout tree
    // parent box may have changed.
    SetForceReattachLayoutTree();
  }

  // Queue this node for
  // StyleEngine::DetachDisplayLockedFlatTreeMovedNodesIfNeeded so moved layout
  // trees under locked ancestors are detached once slot assignments are clean.
  // Also queue when display locks track state preserved across moveBefore() or
  // slot reassignment (top-layer elements, a focused element, or active view
  // transitions), even if the destination skips style recalc or the node had no
  // style.
  if ((!skip_marking_style_dirty && had_style_or_layout) ||
      (IsElementNode() &&
       GetDocument().GetDisplayLockDocumentState().NeedsNodeMoveUpdate())) {
    GetDocument().GetStyleEngine().AddFlatTreeMovedNode(*this);
    GetDocument().ScheduleLayoutTreeUpdateIfNeeded();
  }
}

void Node::RemovedFromFlatTree() {
  if (Element* element = DynamicTo<Element>(this)) {
    element->DetachOverscroll();
  }

  StyleEngine& engine = GetDocument().GetStyleEngine();
  StyleEngine::DetachLayoutTreeScope detach_scope(engine);
  // This node was previously part of the flat tree, but due to slot re-
  // assignment it no longer is. We need to detach the layout tree and notify
  // the StyleEngine in case the StyleRecalcRoot is removed from the flat tree.
  {
    StyleEngine::DOMRemovalScope style_scope(engine);
    DetachLayoutTree();
  }
  GetDocument().GetStyleEngine().FlatTreePositionChanged(*this);
  // Removing a node from the flat tree (e.g. unslotting a top-layer, focused,
  // or transitioning element) preserves those states without firing their
  // normal removal notifications. Queue a node-move check so ancestor display
  // locks update once slot assignments are clean.
  if (IsElementNode() &&
      GetDocument().GetDisplayLockDocumentState().NeedsNodeMoveUpdate()) {
    engine.AddFlatTreeMovedNode(*this);
    GetDocument().ScheduleLayoutTreeUpdateIfNeeded();
  }
}

void Node::RegisterScrollTimeline(ScrollTimeline* timeline) {
  EnsureRareData().RegisterScrollTimeline(timeline).RefreshNode(*this);
}
void Node::UnregisterScrollTimeline(ScrollTimeline* timeline) {
  EnsureRareData().UnregisterScrollTimeline(timeline).RefreshNode(*this);
}

void Node::SetManuallyAssignedSlot(HTMLSlotElement* slot) {
  EnsureFlatTreeNodeData().SetManuallyAssignedSlot(slot);
}
HTMLSlotElement* Node::ManuallyAssignedSlot() {
  if (FlatTreeNodeData* data = GetFlatTreeNodeData()) {
    return data->ManuallyAssignedSlot();
  }
  return nullptr;
}

HeapHashSet<Member<TreeScope>> Node::GetAncestorTreeScopes() const {
  HeapHashSet<Member<TreeScope>> ancestor_tree_scopes;
  for (TreeScope* scope = &GetTreeScope(); scope;
       scope = scope->ParentTreeScope()) {
    ancestor_tree_scopes.insert(scope);
  }
  return ancestor_tree_scopes;
}

void Node::SetCachedDirectionality(TextDirection direction) {
  switch (direction) {
    case TextDirection::kRtl:
      SetFlag(kCachedDirectionalityIsRtl);
      break;
    case TextDirection::kLtr:
      ClearFlag(kCachedDirectionalityIsRtl);
      break;
  }
}

void Node::AddConsoleMessage(mojom::blink::ConsoleMessageSource source,
                             mojom::blink::ConsoleMessageLevel level,
                             const String& message) {
  auto* console_message =
      MakeGarbageCollected<ConsoleMessage>(source, level, message);
  console_message->SetNodes(GetDocument().GetFrame(), {GetTypedDomNodeId()});
  GetDocument().AddConsoleMessage(console_message);
}

void Node::Trace(Visitor* visitor) const {
  visitor->Trace(tree_scope_);
  visitor->Trace(parent_or_shadow_host_node_);
  visitor->Trace(previous_);
  visitor->Trace(next_);
  visitor->Trace(layout_object_);
  visitor->Trace(data_);
  EventTarget::Trace(visitor);
}

}  // namespace blink

#if DCHECK_IS_ON()

void ShowNode(const blink::Node* node) {
  if (node) {
    LOG(INFO) << *node;
  } else {
    LOG(INFO) << "Cannot showNode for <null>";
  }
}

void ShowTree(const blink::Node* node) {
  if (node) {
    LOG(INFO) << "\n" << node->ToTreeStringForThis().Utf8();
  } else {
    LOG(INFO) << "Cannot showTree for <null>";
  }
}

void ShowNodePath(const blink::Node* node) {
  if (node) {
    std::stringstream stream;
    node->PrintNodePathTo(stream);
    LOG(INFO) << stream.str();
  } else {
    LOG(INFO) << "Cannot showNodePath for <null>";
  }
}

#endif
