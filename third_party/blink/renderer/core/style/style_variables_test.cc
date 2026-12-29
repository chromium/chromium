// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/style/style_variables.h"

#include "third_party/blink/renderer/core/css/css_test_helpers.h"
#include "third_party/blink/renderer/core/css/css_variable_data.h"
#include "third_party/blink/renderer/core/css/parser/css_tokenizer.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"

namespace blink {
namespace {

class StyleVariablesTest : public PageTestBase {};

// Generate strings until we find two that go into the same slot
// (this will always happen in at most n+1 tries). (This presupposes
// 64-bit; on 32-bit, the strings will generally not collide.)
std::pair<AtomicString, AtomicString> CollidingNames() {
  std::array<AtomicString, 16> strings;
  for (unsigned i = 0; i < 17; ++i) {
    char buf[16];
    snprintf(buf, sizeof(buf), "--s-%u", i);
    AtomicString s(buf);
    unsigned slot = (reinterpret_cast<uintptr_t>(s.Impl()) >> 4) & 15;
    if (strings[slot].IsNull()) {
      strings[slot] = s;
    } else {
      return {strings[slot], s};
    }
  }
  return {};
}

TEST_F(StyleVariablesTest, EmptyEqual) {
  StyleVariables vars1;
  StyleVariables vars2;
  EXPECT_EQ(vars1, vars1);
  EXPECT_EQ(vars2, vars2);
  EXPECT_EQ(vars1, vars2);
}

TEST_F(StyleVariablesTest, Copy) {
  auto* foo_data = css_test_helpers::CreateVariableData("foo");
  const CSSValue* foo_value = css_test_helpers::CreateCustomIdent("foo");
  AtomicString x_string("--x");

  StyleVariables vars1;
  vars1.SetData(x_string, foo_data);
  vars1.SetValue(x_string, foo_value);

  StyleVariables vars2(vars1);
  EXPECT_EQ(foo_data, vars2.GetData(x_string).value_or(nullptr));
  EXPECT_EQ(foo_value, vars2.GetValue(x_string).value_or(nullptr));
  EXPECT_EQ(vars1, vars2);
}

TEST_F(StyleVariablesTest, Assignment) {
  auto* foo_data = css_test_helpers::CreateVariableData("foo");
  const CSSValue* foo_value = css_test_helpers::CreateCustomIdent("foo");
  AtomicString x_string("--x");
  AtomicString y_string("--y");
  AtomicString z_string("--z");

  StyleVariables vars1;
  vars1.SetData(x_string, foo_data);
  vars1.SetValue(x_string, foo_value);
  EXPECT_EQ(foo_data, vars1.GetData(x_string).value_or(nullptr));
  EXPECT_EQ(foo_value, vars1.GetValue(x_string).value_or(nullptr));

  StyleVariables vars2;
  EXPECT_FALSE(vars2.GetData(x_string).has_value());
  EXPECT_FALSE(vars2.GetValue(x_string).has_value());

  vars2.SetData(y_string, foo_data);
  vars2.SetValue(y_string, foo_value);
  EXPECT_EQ(foo_data, vars2.GetData(y_string).value_or(nullptr));
  EXPECT_EQ(foo_value, vars2.GetValue(y_string).value_or(nullptr));

  vars2 = vars1;
  EXPECT_TRUE(vars2.GetData(x_string).has_value());
  EXPECT_TRUE(vars2.GetValue(x_string).has_value());
  EXPECT_FALSE(vars2.GetData(y_string).has_value());
  EXPECT_FALSE(vars2.GetValue(y_string).has_value());
  EXPECT_EQ(vars1, vars2);

  vars2.SetData(z_string, foo_data);
  vars2.SetValue(z_string, foo_value);
  EXPECT_EQ(foo_data, vars2.GetData(z_string).value_or(nullptr));
  EXPECT_EQ(foo_value, vars2.GetValue(z_string).value_or(nullptr));

  // Should not affect vars1:
  EXPECT_FALSE(vars1.GetData(y_string).has_value());
  EXPECT_FALSE(vars1.GetValue(y_string).has_value());
  EXPECT_FALSE(vars1.GetData(z_string).has_value());
  EXPECT_FALSE(vars1.GetValue(z_string).has_value());
}

TEST_F(StyleVariablesTest, GetNames) {
  AtomicString x_string("--x");
  AtomicString y_string("--y");
  StyleVariables vars;
  vars.SetData(x_string, css_test_helpers::CreateVariableData("foo"));
  vars.SetData(y_string, css_test_helpers::CreateVariableData("bar"));

  HashSet<AtomicString> names;
  vars.CollectNames(names);
  EXPECT_EQ(2u, names.size());
  EXPECT_TRUE(names.Contains(x_string));
  EXPECT_TRUE(names.Contains(y_string));
}

// CSSVariableData

TEST_F(StyleVariablesTest, IsEmptyData) {
  AtomicString x_string("--x");
  StyleVariables vars;
  EXPECT_TRUE(vars.IsEmpty());
  vars.SetData(x_string, css_test_helpers::CreateVariableData("foo"));
  EXPECT_FALSE(vars.IsEmpty());
}

TEST_F(StyleVariablesTest, SetData) {
  AtomicString x_string("--x");
  StyleVariables vars;

  auto* foo = css_test_helpers::CreateVariableData("foo");
  auto* bar = css_test_helpers::CreateVariableData("bar");

  EXPECT_FALSE(vars.GetData(x_string).has_value());

  vars.SetData(x_string, foo);
  EXPECT_EQ(foo, vars.GetData(x_string).value_or(nullptr));

  vars.SetData(x_string, bar);
  EXPECT_EQ(bar, vars.GetData(x_string).value_or(nullptr));
}

TEST_F(StyleVariablesTest, SetNullData) {
  AtomicString x_string("--x");
  StyleVariables vars;
  EXPECT_FALSE(vars.GetData(x_string).has_value());
  vars.SetData(x_string, nullptr);
  auto data = vars.GetData(x_string);
  ASSERT_TRUE(data.has_value());
  EXPECT_EQ(nullptr, data.value());
}

TEST_F(StyleVariablesTest, SingleDataSamePointer) {
  AtomicString x_string("--x");
  auto* data = css_test_helpers::CreateVariableData("foo");
  StyleVariables vars1;
  StyleVariables vars2;
  vars1.SetData(x_string, data);
  vars2.SetData(x_string, data);
  EXPECT_EQ(vars1, vars2);
}

TEST_F(StyleVariablesTest, SingleDataSameContent) {
  AtomicString x_string("--x");
  StyleVariables vars1;
  StyleVariables vars2;
  vars1.SetData(x_string, css_test_helpers::CreateVariableData("foo"));
  vars2.SetData(x_string, css_test_helpers::CreateVariableData("foo"));
  EXPECT_EQ(vars1, vars2);
}

TEST_F(StyleVariablesTest, SingleDataContentNotEqual) {
  AtomicString x_string("--x");
  StyleVariables vars1;
  StyleVariables vars2;
  vars1.SetData(x_string, css_test_helpers::CreateVariableData("foo"));
  vars2.SetData(x_string, css_test_helpers::CreateVariableData("bar"));
  EXPECT_NE(vars1, vars2);
}

TEST_F(StyleVariablesTest, DifferentDataSize) {
  AtomicString x_string("--x");
  AtomicString y_string("--y");
  StyleVariables vars1;
  StyleVariables vars2;
  vars1.SetData(x_string, css_test_helpers::CreateVariableData("foo"));
  vars2.SetData(x_string, css_test_helpers::CreateVariableData("bar"));
  vars2.SetData(y_string, css_test_helpers::CreateVariableData("foz"));
  EXPECT_NE(vars1, vars2);
}

// Add enough values that we cannot keep all of them in the root trie node.
TEST_F(StyleVariablesTest, ManyValues) {
  StyleVariables vars1;
  for (int i = 0; i < 100; ++i) {
    char key[64], value[64];
    snprintf(key, sizeof(key), "--prop-%d", i);
    snprintf(value, sizeof(value), "value%d", i);
    vars1.SetData(AtomicString(key),
                  css_test_helpers::CreateVariableData(value));
  }
  StyleVariables vars2(vars1);
  for (int i = 100; i < 200; ++i) {
    char key[64], value[64];
    snprintf(key, sizeof(key), "--prop-%d", i);
    snprintf(value, sizeof(value), "value%d", i);
    vars2.SetData(AtomicString(key),
                  css_test_helpers::CreateVariableData(value));
  }
  EXPECT_NE(vars1, vars2);

  for (int i = 0; i < 200; ++i) {
    char key[64], value[64];
    snprintf(key, sizeof(key), "--prop-%d", i);
    snprintf(value, sizeof(value), "value%d", i);
    if (i < 100) {
      ASSERT_TRUE(vars1.GetData(AtomicString(key)).has_value());
      EXPECT_EQ((*vars1.GetData(AtomicString(key)))->OriginalText(), value);
    } else {
      EXPECT_FALSE(vars1.GetData(AtomicString(key)).has_value());
    }
    ASSERT_TRUE(vars2.GetData(AtomicString(key)).has_value());
    EXPECT_EQ((*vars2.GetData(AtomicString(key)))->OriginalText(), value);
  }
}

// CSSValue

TEST_F(StyleVariablesTest, IsEmptyValue) {
  AtomicString x_string("--x");
  StyleVariables vars;
  EXPECT_TRUE(vars.IsEmpty());
  vars.SetValue(x_string, css_test_helpers::CreateCustomIdent("foo"));
  EXPECT_FALSE(vars.IsEmpty());
}

TEST_F(StyleVariablesTest, SetValue) {
  AtomicString x_string("--x");
  StyleVariables vars;

  const CSSValue* foo = css_test_helpers::CreateCustomIdent("foo");
  const CSSValue* bar = css_test_helpers::CreateCustomIdent("bar");

  EXPECT_FALSE(vars.GetValue(x_string).has_value());

  vars.SetValue(x_string, foo);
  EXPECT_EQ(foo, vars.GetValue(x_string).value_or(nullptr));

  vars.SetValue(x_string, bar);
  EXPECT_EQ(bar, vars.GetValue(x_string).value_or(nullptr));
}

TEST_F(StyleVariablesTest, SetNullValue) {
  AtomicString x_string("--x");
  StyleVariables vars;
  EXPECT_FALSE(vars.GetValue(x_string).has_value());
  vars.SetValue(x_string, nullptr);
  auto value = vars.GetValue(x_string);
  ASSERT_TRUE(value.has_value());
  EXPECT_EQ(nullptr, value.value());
}

TEST_F(StyleVariablesTest, SingleValueSamePointer) {
  AtomicString x_string("--x");
  const CSSValue* foo = css_test_helpers::CreateCustomIdent("foo");
  StyleVariables vars1;
  StyleVariables vars2;
  vars1.SetValue(x_string, foo);
  vars2.SetValue(x_string, foo);
  EXPECT_EQ(vars1, vars2);
}

TEST_F(StyleVariablesTest, SingleValueSameContent) {
  AtomicString x_string("--x");
  StyleVariables vars1;
  StyleVariables vars2;
  vars1.SetValue(x_string, css_test_helpers::CreateCustomIdent("foo"));
  vars2.SetValue(x_string, css_test_helpers::CreateCustomIdent("foo"));
  EXPECT_EQ(vars1, vars2);
}

TEST_F(StyleVariablesTest, SingleValueContentNotEqual) {
  AtomicString x_string("--x");
  StyleVariables vars1;
  StyleVariables vars2;
  vars1.SetValue(x_string, css_test_helpers::CreateCustomIdent("foo"));
  vars2.SetValue(x_string, css_test_helpers::CreateCustomIdent("bar"));
  EXPECT_NE(vars1, vars2);
}

TEST_F(StyleVariablesTest, DifferentValueSize) {
  AtomicString x_string("--x");
  AtomicString y_string("--y");
  StyleVariables vars1;
  StyleVariables vars2;
  vars1.SetValue(x_string, css_test_helpers::CreateCustomIdent("foo"));
  vars2.SetValue(x_string, css_test_helpers::CreateCustomIdent("bar"));
  vars2.SetValue(y_string, css_test_helpers::CreateCustomIdent("foz"));
  EXPECT_NE(vars1, vars2);
}

TEST_F(StyleVariablesTest, CollisionComparison) {
  auto [s1, s2] = CollidingNames();
  ASSERT_FALSE(s1.IsNull());
  ASSERT_FALSE(s2.IsNull());

  // Due to the collision, vars1 will have a child. vars2 will not.
  StyleVariables vars1;
  vars1.SetData(s1, nullptr);
  vars1.SetData(s2, nullptr);

  StyleVariables vars2;

  // This will crash if we don't deal with nullptr comparisons properly.
  EXPECT_NE(vars1, vars2);
}

TEST_F(StyleVariablesTest, CollisionInsertionOrder) {
  auto [s1, s2] = CollidingNames();
  ASSERT_FALSE(s1.IsNull());
  ASSERT_FALSE(s2.IsNull());

  StyleVariables vars1;
  vars1.SetData(s1, css_test_helpers::CreateVariableData("foo"));
  vars1.SetData(s2, css_test_helpers::CreateVariableData("bar"));

  StyleVariables vars2;
  vars2.SetData(s2, css_test_helpers::CreateVariableData("bar"));
  vars2.SetData(s1, css_test_helpers::CreateVariableData("foo"));

  EXPECT_EQ(vars1, vars2);
}

TEST_F(StyleVariablesTest, CollisionCopyOnWrite) {
  auto [s1, s2] = CollidingNames();
  ASSERT_FALSE(s1.IsNull());
  ASSERT_FALSE(s2.IsNull());
  auto* foo = css_test_helpers::CreateVariableData("foo");
  auto* bar = css_test_helpers::CreateVariableData("bar");

  StyleVariables vars1;
  vars1.SetData(s1, foo);
  vars1.SetData(s2, bar);
  // vars1 is not shared yet, so this overwrites in place.
  vars1.SetData(s2, foo);
  StyleVariables vars2 = vars1;
  vars2.SetData(s2, bar);

  EXPECT_EQ(foo, vars1.GetData(s2).value_or(nullptr));
  EXPECT_EQ(foo, vars2.GetData(s1).value_or(nullptr));
  EXPECT_EQ(bar, vars2.GetData(s2).value_or(nullptr));
  EXPECT_NE(vars1, vars2);

  StyleVariables vars3;
  vars3.SetData(s1, foo);
  vars3.SetData(s2, bar);
  EXPECT_EQ(vars2, vars3);
}

TEST_F(StyleVariablesTest, ThreeCollidingNames) {
  // Generate strings until three go into the same slot (in at most 2n+1
  // tries).
  constexpr unsigned kShift = sizeof(AtomicString) == 8 ? 4 : 3;
  std::array<Vector<AtomicString>, 16> strings;
  Vector<AtomicString>* names = nullptr;
  for (unsigned i = 0; i < 33 && !names; ++i) {
    char buf[16];
    snprintf(buf, sizeof(buf), "--s-%u", i);
    AtomicString s(buf);
    Vector<AtomicString>& slot =
        strings[(reinterpret_cast<uintptr_t>(s.Impl()) >> kShift) & 15];
    slot.push_back(s);
    if (slot.size() == 3) {
      names = &slot;
    }
  }
  ASSERT_TRUE(names);
  std::array<CSSVariableData*, 3> data = {
      css_test_helpers::CreateVariableData("a"),
      css_test_helpers::CreateVariableData("b"),
      css_test_helpers::CreateVariableData("c")};

  StyleVariables vars1;
  StyleVariables vars2;
  for (unsigned i = 0; i < 3; ++i) {
    vars1.SetData((*names)[i], data[i]);
    vars2.SetData((*names)[2 - i], data[2 - i]);
  }

  EXPECT_EQ(vars1, vars2);
  for (unsigned i = 0; i < 3; ++i) {
    EXPECT_EQ(data[i], vars1.GetData((*names)[i]).value_or(nullptr));
  }

  // Adding the third key to a shared two-key node must not change it.
  StyleVariables vars3;
  vars3.SetData((*names)[0], data[0]);
  vars3.SetData((*names)[1], data[1]);
  StyleVariables vars4 = vars3;
  vars4.SetData((*names)[2], data[2]);
  EXPECT_EQ(vars1, vars4);
  EXPECT_FALSE(vars3.GetData((*names)[2]).has_value());
  for (unsigned i = 0; i < 2; ++i) {
    EXPECT_EQ(data[i], vars3.GetData((*names)[i]).value_or(nullptr));
  }
}

}  // namespace
}  // namespace blink
