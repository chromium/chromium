// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/parser/atomic_html_token.h"

#include <cstddef>
#include <string_view>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_attr_cache.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {

TEST(AtomicHTMLTokenTest, EmptyAttributeValueFromHTMLToken) {
  test::TaskEnvironment task_environment;
  HTMLToken token;
  token.BeginStartTag('a');
  token.AddNewAttribute('b');
  token.AddNewAttribute('c');

  AtomicHTMLToken atoken(token);

  const blink::Attribute* attribute_b = atoken.GetAttributeItem(
      QualifiedName(AtomicString(), AtomicString("b"), AtomicString()));
  ASSERT_TRUE(attribute_b);
  EXPECT_FALSE(attribute_b->Value().IsNull());
  EXPECT_TRUE(attribute_b->Value().empty());

  const blink::Attribute* attribute_c = atoken.GetAttributeItem(
      QualifiedName(AtomicString(), AtomicString("c"), AtomicString()));
  ASSERT_TRUE(attribute_c);
  EXPECT_FALSE(attribute_c->Value().IsNull());
  EXPECT_TRUE(attribute_c->Value().empty());

  const blink::Attribute* attribute_d = atoken.GetAttributeItem(
      QualifiedName(AtomicString(), AtomicString("d"), AtomicString()));
  EXPECT_FALSE(attribute_d);
}

TEST(AtomicHTMLTokenTest, HasEntity) {
  test::TaskEnvironment task_environment;
  HTMLToken token1;
  token1.EnsureIsCharacterToken();
  AtomicHTMLToken atoken1(token1);
  EXPECT_FALSE(atoken1.HasEntity());

  HTMLToken token2;
  token2.EnsureIsCharacterToken();
  token2.SetHasEntity();
  AtomicHTMLToken atoken2(token2);
  EXPECT_TRUE(atoken2.HasEntity());
}

TEST(AtomicHTMLTokenTest, ParserAttrCacheHitsAndSpecialAttrTracking) {
  test::TaskEnvironment task_environment;
  HTMLParserAttrCache attr_cache;

  auto AddAttr = [](HTMLToken& token, std::string_view name,
                    std::string_view value) {
    ASSERT_FALSE(name.empty());
    token.AddNewAttribute(name[0]);
    for (size_t i = 1; i < name.size(); ++i) {
      token.AppendToAttributeName(name[i]);
    }
    for (char ch : value) {
      token.AppendToAttributeValue(ch);
    }
  };

  auto InitToken = [&AddAttr](HTMLToken& token, bool include_special) {
    token.BeginStartTag('d');
    AddAttr(token, "data-custom-attr", "repeated-long-attribute-value");
    if (include_special) {
      AddAttr(token, "is", "my-div");
      AddAttr(token, "customelementregistry", "");
    }
  };

  HTMLToken first_raw;
  InitToken(first_raw, /*include_special=*/true);
  AtomicHTMLToken first(first_raw, &attr_cache);
  EXPECT_TRUE(first.HasIsAttribute());
  EXPECT_TRUE(first.HasCustomElementRegistryAttribute());
  ASSERT_TRUE(first.GetIsAttributeItem());
  EXPECT_EQ(first.GetIsAttributeItem()->Value(), "my-div");

  HTMLToken second_raw;
  InitToken(second_raw, /*include_special=*/false);
  AtomicHTMLToken second(second_raw, &attr_cache);
  EXPECT_FALSE(second.HasIsAttribute());
  EXPECT_FALSE(second.HasCustomElementRegistryAttribute());
  EXPECT_EQ(second.GetIsAttributeItem(), nullptr);
  EXPECT_EQ(first.Attributes()[0].GetName().Impl(),
            second.Attributes()[0].GetName().Impl());
  EXPECT_EQ(first.Attributes()[0].Value().Impl(),
            second.Attributes()[0].Value().Impl());
}

}  // namespace blink
