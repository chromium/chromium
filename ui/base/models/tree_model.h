// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_BASE_MODELS_TREE_MODEL_H_
#define UI_BASE_MODELS_TREE_MODEL_H_

#include <concepts>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/component_export.h"
#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"

namespace ui {

class TreeModel;

// TreeModelNode --------------------------------------------------------------

// Node in a TreeModel hierarchy. Subclasses may attach domain-specific data to
// nodes. Standalone subtrees may be populated via TreeModelNode::Add() and
// configured before attaching their root to a TreeModel; once owned by a
// TreeModel, all tree mutations must go through TreeModel so observers stay
// synchronized.
class COMPONENT_EXPORT(UI_BASE) TreeModelNode {
 public:
  using TreeNodes = std::vector<std::unique_ptr<TreeModelNode>>;

  TreeModelNode();
  explicit TreeModelNode(std::u16string title);
  TreeModelNode(const TreeModelNode&) = delete;
  TreeModelNode& operator=(const TreeModelNode&) = delete;
  virtual ~TreeModelNode();

  // Adds `node` as a child of this node at `index`, or at the end when `index`
  // is omitted, and returns a raw pointer to it. May only be called before this
  // node's tree is attached to a TreeModel; use TreeModel::Add() afterwards.
  template <typename NodeType = TreeModelNode>
    requires std::derived_from<NodeType, TreeModelNode>
  NodeType* Add(std::unique_ptr<NodeType> node, size_t index) {
    NodeType* ptr = node.get();
    AddImpl(std::move(node), index);
    return ptr;
  }

  template <typename NodeType = TreeModelNode>
    requires std::derived_from<NodeType, TreeModelNode>
  NodeType* Add(std::unique_ptr<NodeType> node) {
    return Add(std::move(node), children_.size());
  }

  // Returns this node's parent, or nullptr if this is a root node.
  const TreeModelNode* parent() const { return parent_; }
  TreeModelNode* parent() { return parent_; }

  // Returns this node's direct children.
  const TreeNodes& children() const { return children_; }

  // Returns the index of `node` in `children()`, or `std::nullopt` if `node` is
  // not a direct child. `node` must be non-null.
  std::optional<size_t> GetIndexOf(const TreeModelNode* node) const;

  // Returns the title for the node.
  const std::u16string& GetTitle() const;

  // Returns the accessible title for the node, falling back to the placeholder
  // accessible title when the title is empty.
  const std::u16string& GetAccessibleTitle() const;

  // Sets the fallback accessible title returned when `GetTitle()` is empty. May
  // only be called before this node's tree is attached to a TreeModel.
  void SetPlaceholderAccessibleTitle(
      std::u16string placeholder_accessible_title);

 private:
  friend class TreeModel;

  const TreeModelNode* GetRootAncestor() const;
  void AddImpl(std::unique_ptr<TreeModelNode> node, size_t index);
  void InsertChild(std::unique_ptr<TreeModelNode> node, size_t index);
  std::unique_ptr<TreeModelNode> RemoveChild(size_t index);

  std::u16string title_;
  std::u16string placeholder_accessible_title_;
  raw_ptr<TreeModelNode> parent_ = nullptr;
  // True when this node is the root of a live TreeModel.
  bool owned_by_model_ = false;
  TreeNodes children_;
};

// Observer for the TreeModel. Notified of significant events to the model.
class COMPONENT_EXPORT(UI_BASE) TreeModelObserver
    : public base::CheckedObserver {
 public:
  // Notification that a node was added to `parent` at `index`.
  virtual void TreeNodeAdded(TreeModel* model,
                             TreeModelNode* parent,
                             size_t index) {}

  // Notification that a node was removed from `parent` at `index`.
  virtual void TreeNodeRemoved(TreeModel* model,
                               TreeModelNode* parent,
                               size_t index) {}

  // Notification that the contents of `node` have changed.
  virtual void TreeNodeChanged(TreeModel* model, TreeModelNode* node) {}

 protected:
  ~TreeModelObserver() override;
};

// TreeModel ------------------------------------------------------------------

// Owns a hierarchy of TreeModelNodes rooted at `GetRoot()` and notifies
// TreeModelObservers when nodes are added, removed, or renamed.
class COMPONENT_EXPORT(UI_BASE) TreeModel {
 public:
  // Constructs a model owning `root`, which must be non-null and have no
  // parent.
  explicit TreeModel(std::unique_ptr<TreeModelNode> root);
  TreeModel(const TreeModel&) = delete;
  TreeModel& operator=(const TreeModel&) = delete;
  virtual ~TreeModel();

  // Returns the root of the tree (never null). This may or may not be shown in
  // the tree, see SetRootShown for details.
  TreeModelNode* GetRoot();
  const TreeModelNode* GetRoot() const;

  // Inserts `node` under `parent` (which must belong to this model) at `index`,
  // or at the end when `index` is omitted, notifies observers, and returns a
  // raw pointer to the added node.
  template <typename NodeType = TreeModelNode>
    requires std::derived_from<NodeType, TreeModelNode>
  NodeType* Add(TreeModelNode* parent,
                std::unique_ptr<NodeType> node,
                size_t index) {
    NodeType* ptr = node.get();
    AddImpl(parent, std::move(node), index);
    return ptr;
  }

  template <typename NodeType = TreeModelNode>
    requires std::derived_from<NodeType, TreeModelNode>
  NodeType* Add(TreeModelNode* parent, std::unique_ptr<NodeType> node) {
    NodeType* ptr = node.get();
    AddImpl(parent, std::move(node), std::nullopt);
    return ptr;
  }

  // Removes `node` (which must belong to this model and not be the root) from
  // its parent, notifies observers, and returns ownership of `node`.
  std::unique_ptr<TreeModelNode> Remove(TreeModelNode* node);

  // Adds an observer of the model. All observers must be removed before the
  // model is destroyed.
  void AddObserver(TreeModelObserver* observer);

  // Removes an observer of the model.
  void RemoveObserver(TreeModelObserver* observer);

  // Sets the title of `node` (which must belong to this model) and notifies
  // observers. Subclasses may override this to filter user edits.
  virtual void SetTitle(TreeModelNode* node, const std::u16string& title);

 private:
  void AddImpl(TreeModelNode* parent,
               std::unique_ptr<TreeModelNode> node,
               std::optional<size_t> index);

  base::ObserverList<TreeModelObserver, /*check_empty=*/true> observer_list_;
  std::unique_ptr<TreeModelNode> root_;
};

}  // namespace ui

#endif  // UI_BASE_MODELS_TREE_MODEL_H_
