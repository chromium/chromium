// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/oof_positioned_node.h"

namespace blink {

namespace {

#ifndef NDEBUG

void DumpRecursive(const FragmentedOofPath& path,
                   int indentation,
                   StringBuilder* builder) {
  for (int i = 0; i < indentation; i++) {
    builder->Append(" ");
  }
  builder->Append(path.GetLayoutBox().ToString());
  builder->Append(" ");
  builder->Append("offset:");
  builder->Append(
      path.GetFragmentedOofInfo().OffsetInContainingBlock().ToString());
  builder->Append("px\n");
  if (const FragmentedOofPath* child = path.Child()) {
    DumpRecursive(*child, indentation + 2, builder);
  }
}

#endif  // NDEBUG

}  // anonymous namespace

#ifndef NDEBUG

String FragmentedOofPath::DumpTree() const {
  StringBuilder builder;
  DumpRecursive(*this, 0, &builder);
  return builder.ReleaseString();
}

void FragmentedOofPath::ShowTree() const {
  LOG(INFO) << "\n" << DumpTree().Utf8();
}

#endif  // NDEBUG

template <>
void OofPositionedNode<PhysicalOffset, PhysicalStaticPosition>::Trace(
    Visitor* visitor) const {
  // Some poor-man's RTTI here, which will go away with FragmentedOofInCb, at
  // which point TraceAfterDispatch() can be merged into Trace().
  if (is_for_fragmentation_) {
    static_cast<const PhysicalOofNodeForFragmentation*>(this)
        ->TraceAfterDispatch(visitor);
  } else {
    TraceAfterDispatch(visitor);
  }
}

template <>
void OofPositionedNode<LogicalOffset, LogicalStaticPosition>::Trace(
    Visitor* visitor) const {
  // Some poor-man's RTTI here, which will go away with FragmentedOofInCb, at
  // which point TraceAfterDispatch() can be merged into Trace().
  if (is_for_fragmentation_) {
    static_cast<const LogicalOofNodeForFragmentation*>(this)
        ->TraceAfterDispatch(visitor);
  } else {
    TraceAfterDispatch(visitor);
  }
}

PhysicalOofPositionedNode LogicalOofPositionedNodeToPhysical(
    const LogicalOofPositionedNode& logical,
    const WritingModeConverter& converter) {
  OofInlineContainer<PhysicalOffset> inline_container(
      logical.InlineContainer(),
      converter.ToPhysical(logical.InlineContainerInfo().RelativeOffset(),
                           converter.OuterSize()));
  return PhysicalOofPositionedNode(
      logical.Node(), logical.GetBreakToken(),
      logical.StaticPosition().ConvertToPhysical(converter),
      logical.RequiresContentBeforeBreaking(), inline_container,
      logical.GetFragmentedOofPath());
}

LogicalOofPositionedNode PhysicalOofPositionedNodeToLogical(
    const PhysicalOofPositionedNode& physical,
    const WritingModeConverter& converter) {
  OofInlineContainer<LogicalOffset> inline_container(
      physical.InlineContainer(),
      converter.ToLogical(physical.InlineContainerInfo().RelativeOffset(),
                          converter.OuterSize()));
  return LogicalOofPositionedNode(
      physical.Node(), physical.GetBreakToken(),
      physical.StaticPosition().ConvertToLogical(converter),
      physical.RequiresContentBeforeBreaking(), inline_container,
      physical.GetFragmentedOofPath());
}

void PhysicalOofNodeForFragmentation::TraceAfterDispatch(
    Visitor* visitor) const {
  PhysicalOofPositionedNode::TraceAfterDispatch(visitor);
  visitor->Trace(containing_block);
  visitor->Trace(fixedpos_containing_block);
  visitor->Trace(fixedpos_inline_container);
}

void LogicalOofNodeForFragmentation::TraceAfterDispatch(
    Visitor* visitor) const {
  LogicalOofPositionedNode::TraceAfterDispatch(visitor);
  visitor->Trace(containing_block);
  visitor->Trace(fixedpos_containing_block);
  visitor->Trace(fixedpos_inline_container);
}

}  // namespace blink
