// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/models/tree_model.h"

#include <memory>
#include <string>

#include "base/scoped_observation.h"
#include "base/strings/stringprintf.h"
#include "base/test/gtest_util.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ui {

class TreeModelTest : public testing::Test, public TreeModelObserver {
 public:
  TreeModelTest() = default;

  TreeModelTest(const TreeModelTest&) = delete;
  TreeModelTest& operator=(const TreeModelTest&) = delete;

  ~TreeModelTest() override = default;

 protected:
  std::string GetObserverCountStateAndClear() {
    std::string result(base::StringPrintf("added=%d removed=%d changed=%d",
                                          added_count_, removed_count_,
                                          changed_count_));
    added_count_ = removed_count_ = changed_count_ = 0;
    return result;
  }

 private:
  // Overridden from TreeModelObserver:
  void TreeNodeAdded(TreeModel* model,
                     TreeModelNode* parent,
                     size_t index) override {
    added_count_++;
  }
  void TreeNodeRemoved(TreeModel* model,
                       TreeModelNode* parent,
                       size_t index) override {
    removed_count_++;
  }
  void TreeNodeChanged(TreeModel* model, TreeModelNode* node) override {
    changed_count_++;
  }

  int added_count_ = 0;
  int removed_count_ = 0;
  int changed_count_ = 0;
};

// Verifies if the model is properly adding a new node in the tree and
// notifying the observers.
// The tree looks like this:
// root
// +-- child1
//     +-- foo1
//     +-- foo2
// +-- child2
TEST_F(TreeModelTest, AddNode) {
  TreeModel model(std::make_unique<TreeModelNode>());
  TreeModelNode* root = model.GetRoot();
  base::ScopedObservation<TreeModel, TreeModelObserver> observation(this);
  observation.Observe(&model);

  TreeModelNode* child1 = model.Add(root, std::make_unique<TreeModelNode>(), 0);

  EXPECT_EQ("added=1 removed=0 changed=0", GetObserverCountStateAndClear());

  for (size_t i = 0; i < 2; ++i) {
    model.Add(child1, std::make_unique<TreeModelNode>(), i);
  }

  TreeModelNode* child2 = model.Add(root, std::make_unique<TreeModelNode>(), 1);

  EXPECT_EQ("added=3 removed=0 changed=0", GetObserverCountStateAndClear());

  EXPECT_EQ(2u, root->children().size());
  EXPECT_EQ(2u, child1->children().size());
  EXPECT_EQ(0u, child2->children().size());
}

// Verifies if the model is properly removing a node from the tree
// and notifying the observers.
TEST_F(TreeModelTest, RemoveNode) {
  auto root_node = std::make_unique<TreeModelNode>();
  TreeModelNode* child1 = root_node->Add(std::make_unique<TreeModelNode>(), 0);
  TreeModel model(std::move(root_node));
  TreeModelNode* root = model.GetRoot();
  base::ScopedObservation<TreeModel, TreeModelObserver> observation(this);
  observation.Observe(&model);

  EXPECT_FALSE(root->children().empty());

  // Now remove |child1| from |root| and release the memory.
  model.Remove(child1);

  EXPECT_EQ("added=0 removed=1 changed=0", GetObserverCountStateAndClear());

  EXPECT_TRUE(root->children().empty());
}

// Verifies if GetIndexOf() returns the correct index for the specified node.
// The tree looks like this:
// root
// +-- child1
//     +-- foo1
// +-- child2
TEST_F(TreeModelTest, GetIndexOf) {
  TreeModelNode root;

  TreeModelNode* child1 = root.Add(std::make_unique<TreeModelNode>(), 0);
  TreeModelNode* child2 = root.Add(std::make_unique<TreeModelNode>(), 1);
  TreeModelNode* foo1 = child1->Add(std::make_unique<TreeModelNode>(), 0);

  EXPECT_FALSE(root.GetIndexOf(&root).has_value());
  EXPECT_EQ(0u, root.GetIndexOf(child1));
  EXPECT_EQ(1u, root.GetIndexOf(child2));
  EXPECT_FALSE(root.GetIndexOf(foo1).has_value());

  EXPECT_FALSE(child1->GetIndexOf(&root).has_value());
  EXPECT_FALSE(child1->GetIndexOf(child1).has_value());
  EXPECT_FALSE(child1->GetIndexOf(child2).has_value());
  EXPECT_EQ(0u, child1->GetIndexOf(foo1));

  EXPECT_FALSE(child2->GetIndexOf(&root).has_value());
  EXPECT_FALSE(child2->GetIndexOf(child2).has_value());
  EXPECT_FALSE(child2->GetIndexOf(child1).has_value());
  EXPECT_FALSE(child2->GetIndexOf(foo1).has_value());
}

// Makes sure that we are notified when the node is renamed,
// also makes sure the node is properly renamed.
TEST_F(TreeModelTest, SetTitle) {
  TreeModel model(std::make_unique<TreeModelNode>(u"root"));
  TreeModelNode* root = model.GetRoot();
  base::ScopedObservation<TreeModel, TreeModelObserver> observation(this);
  observation.Observe(&model);

  const std::u16string title(u"root2");
  model.SetTitle(root, title);
  EXPECT_EQ("added=0 removed=0 changed=1", GetObserverCountStateAndClear());
  EXPECT_EQ(title, root->GetTitle());
}

TEST_F(TreeModelTest, BasicOperations) {
  TreeModel model(std::make_unique<TreeModelNode>());
  TreeModelNode* root = model.GetRoot();
  EXPECT_EQ(0u, root->children().size());

  TreeModelNode* child1 = model.Add(root, std::make_unique<TreeModelNode>());
  EXPECT_EQ(1u, root->children().size());
  EXPECT_EQ(root, child1->parent());

  TreeModelNode* child2 = model.Add(root, std::make_unique<TreeModelNode>());
  EXPECT_EQ(2u, root->children().size());
  EXPECT_EQ(child1->parent(), child2->parent());

  std::unique_ptr<TreeModelNode> c2 = model.Remove(child2);
  EXPECT_EQ(1u, root->children().size());
  EXPECT_EQ(nullptr, child2->parent());

  std::unique_ptr<TreeModelNode> c1 = model.Remove(child1);
  EXPECT_EQ(0u, root->children().size());
}

TEST_F(TreeModelTest, PlaceholderAccessibleTitle) {
  auto root_node = std::make_unique<TreeModelNode>();
  root_node->SetPlaceholderAccessibleTitle(u"unnamed");
  TreeModel model(std::move(root_node));
  TreeModelNode* root = model.GetRoot();

  EXPECT_EQ(u"", root->GetTitle());
  EXPECT_EQ(u"unnamed", root->GetAccessibleTitle());

  model.SetTitle(root, u"named");
  EXPECT_EQ(u"named", root->GetAccessibleTitle());

  model.SetTitle(root, u"");
  EXPECT_EQ(u"unnamed", root->GetAccessibleTitle());
}

TEST_F(TreeModelTest, OwnershipInvariants) {
  EXPECT_CHECK_DEATH(TreeModel(nullptr));

  TreeModel model_a(std::make_unique<TreeModelNode>(u"a"));
  TreeModel model_b(std::make_unique<TreeModelNode>(u"b"));
  TreeModelNode* child_b =
      model_b.Add(model_b.GetRoot(), std::make_unique<TreeModelNode>(u"b1"));

  EXPECT_CHECK_DEATH(
      model_a.GetRoot()->Add(std::make_unique<TreeModelNode>(u"direct")));
  EXPECT_CHECK_DEATH(
      model_a.GetRoot()->SetPlaceholderAccessibleTitle(u"placeholder"));
  EXPECT_CHECK_DEATH(model_a.Remove(model_a.GetRoot()));
  EXPECT_CHECK_DEATH(
      model_a.Add(child_b, std::make_unique<TreeModelNode>(u"wrong_model")));
  EXPECT_CHECK_DEATH(model_a.Remove(child_b));
  EXPECT_CHECK_DEATH(model_a.SetTitle(child_b, u"wrong_model"));
}

}  // namespace ui
