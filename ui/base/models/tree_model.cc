// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/models/tree_model.h"

#include <algorithm>

#include "base/check.h"
#include "base/check_op.h"

namespace ui {

TreeModelNode::TreeModelNode() = default;

TreeModelNode::TreeModelNode(std::u16string title) : title_(std::move(title)) {}

TreeModelNode::~TreeModelNode() {
  CHECK(!owned_by_model_);
  for (auto& child : children_) {
    child->parent_ = nullptr;
  }
}

std::optional<size_t> TreeModelNode::GetIndexOf(
    const TreeModelNode* node) const {
  CHECK(node);
  const auto i =
      std::ranges::find(children_, node, &std::unique_ptr<TreeModelNode>::get);
  return i != children_.end()
             ? std::make_optional(static_cast<size_t>(i - children_.begin()))
             : std::nullopt;
}

const std::u16string& TreeModelNode::GetTitle() const {
  return title_;
}

const std::u16string& TreeModelNode::GetAccessibleTitle() const {
  return title_.empty() ? placeholder_accessible_title_ : title_;
}

void TreeModelNode::SetPlaceholderAccessibleTitle(
    std::u16string placeholder_accessible_title) {
  CHECK(!GetRootAncestor()->owned_by_model_);
  placeholder_accessible_title_ = std::move(placeholder_accessible_title);
}

const TreeModelNode* TreeModelNode::GetRootAncestor() const {
  const TreeModelNode* node = this;
  while (node->parent_) {
    node = node->parent_;
  }
  return node;
}

void TreeModelNode::AddImpl(std::unique_ptr<TreeModelNode> node, size_t index) {
  CHECK(!GetRootAncestor()->owned_by_model_);
  InsertChild(std::move(node), index);
}

void TreeModelNode::InsertChild(std::unique_ptr<TreeModelNode> node,
                                size_t index) {
  CHECK(node);
  CHECK_LE(index, children_.size());
  CHECK(!node->parent_);
  CHECK(!node->owned_by_model_);
  CHECK_NE(GetRootAncestor(), node.get());
  node->parent_ = this;
  children_.insert(children_.begin() + static_cast<ptrdiff_t>(index),
                   std::move(node));
}

std::unique_ptr<TreeModelNode> TreeModelNode::RemoveChild(size_t index) {
  CHECK_LT(index, children_.size());
  children_[index]->parent_ = nullptr;
  std::unique_ptr<TreeModelNode> ptr = std::move(children_[index]);
  children_.erase(children_.begin() + static_cast<ptrdiff_t>(index));
  return ptr;
}

TreeModelObserver::~TreeModelObserver() = default;

TreeModel::TreeModel(std::unique_ptr<TreeModelNode> root)
    : root_(std::move(root)) {
  CHECK(root_);
  CHECK(!root_->parent_);
  CHECK(!root_->owned_by_model_);
  root_->owned_by_model_ = true;
}

TreeModel::~TreeModel() {
  root_->owned_by_model_ = false;
}

TreeModelNode* TreeModel::GetRoot() {
  return root_.get();
}

const TreeModelNode* TreeModel::GetRoot() const {
  return root_.get();
}

std::unique_ptr<TreeModelNode> TreeModel::Remove(TreeModelNode* node) {
  CHECK(node);
  TreeModelNode* parent = node->parent();
  CHECK(parent);
  CHECK_EQ(parent->GetRootAncestor(), root_.get());
  const size_t index = parent->GetIndexOf(node).value();
  std::unique_ptr<TreeModelNode> owned_node = parent->RemoveChild(index);
  observer_list_.Notify(&TreeModelObserver::TreeNodeRemoved, this, parent,
                        index);
  return owned_node;
}

void TreeModel::AddObserver(TreeModelObserver* observer) {
  observer_list_.AddObserver(observer);
}

void TreeModel::RemoveObserver(TreeModelObserver* observer) {
  observer_list_.RemoveObserver(observer);
}

void TreeModel::SetTitle(TreeModelNode* node, const std::u16string& title) {
  CHECK(node);
  CHECK_EQ(node->GetRootAncestor(), root_.get());
  node->title_ = title;
  observer_list_.Notify(&TreeModelObserver::TreeNodeChanged, this, node);
}

void TreeModel::AddImpl(TreeModelNode* parent,
                        std::unique_ptr<TreeModelNode> node,
                        std::optional<size_t> index) {
  CHECK(parent);
  CHECK_EQ(parent->GetRootAncestor(), root_.get());
  const size_t insert_index = index.value_or(parent->children().size());
  parent->InsertChild(std::move(node), insert_index);
  observer_list_.Notify(&TreeModelObserver::TreeNodeAdded, this, parent,
                        insert_index);
}

}  // namespace ui
