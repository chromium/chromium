// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/ax_tree_serializer.h"

#include <memory>

#include "base/check.h"
#include "base/memory/raw_ptr.h"
#include "ui/accessibility/ax_node.h"
#include "ui/accessibility/ax_tree.h"

namespace ui {

namespace {

// An implementation of AXTreeSource with AXNode as the node type that delegates
// to an AXTree, so AXTreeSerializer can serialize an AXTree without knowing
// about AXTree directly.
class AXTreeSourceAdapter
    : public AXTreeSource<const AXNode*, AXTreeData*, AXNodeData> {
 public:
  explicit AXTreeSourceAdapter(const AXTree* tree) : tree_(tree) {
    CHECK(tree);
  }
  ~AXTreeSourceAdapter() override = default;

  // AXTreeSource implementation.
  bool GetTreeData(AXTreeData* data) const override {
    *data = tree_->data();
    return true;
  }

  const AXNode* GetRoot() const override { return tree_->root(); }

  const AXNode* GetFromId(AXNodeID id) const override {
    return tree_->GetFromId(id);
  }

  AXNodeID GetId(const AXNode* node) const override { return node->id(); }

  void CacheChildrenIfNeeded(const AXNode*) override {}

  size_t GetChildCount(const AXNode* node) const override {
    return node->children().size();
  }

  const AXNode* ChildAt(const AXNode* node, size_t index) const override {
    return node->children()[index];
  }

  void ClearChildCache(const AXNode*) override {}

  const AXNode* GetParent(const AXNode* node) const override {
    return node->parent();
  }

  bool IsIgnored(const AXNode* node) const override {
    return node->IsIgnored();
  }

  bool IsEqual(const AXNode* node1, const AXNode* node2) const override {
    return node1 == node2;
  }

  const AXNode* GetNull() const override { return nullptr; }

  void SerializeNode(const AXNode* node, AXNodeData* out_data) const override {
    *out_data = node->data();
  }

 private:
  raw_ptr<const AXTree> tree_;
};

}  // namespace

std::unique_ptr<AXTreeSource<const AXNode*, AXTreeData*, AXNodeData>>
CreateAXTreeSource(const AXTree* tree) {
  return std::make_unique<AXTreeSourceAdapter>(tree);
}

ClientTreeNode::ClientTreeNode(AXNodeID id, ClientTreeNode* parent)
    : id(id), parent(parent) {}

ClientTreeNode::~ClientTreeNode() {
}

}  // namespace ui
