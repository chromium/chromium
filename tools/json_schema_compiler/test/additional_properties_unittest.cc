// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "tools/json_schema_compiler/test/additional_properties.h"

#include <memory>
#include <utility>
#include <vector>

#include "extensions/buildflags/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace ap = test::api::additional_properties;

TEST(JsonSchemaCompilerAdditionalPropertiesTest,
    AdditionalPropertiesTypePopulate) {
  {
    base::ListValue list_value;
    list_value.Append("asdf");
    list_value.Append(4);
    base::DictValue type_value;
    type_value.Set("string", "value");
    type_value.Set("other", 9);
    type_value.Set("another", std::move(list_value));
    auto type = ap::AdditionalPropertiesType::FromValue(type_value);
    ASSERT_TRUE(type);
    EXPECT_EQ(type->additional_properties, type_value);
  }
  {
    base::DictValue type_dict;
    type_dict.Set("string", 3);
    auto type = ap::AdditionalPropertiesType::FromValue(type_dict);
    EXPECT_FALSE(type);
  }
}

TEST(JsonSchemaCompilerAdditionalPropertiesTest,
    AdditionalPropertiesParamsCreate) {
  base::DictValue param_object_dict;
  param_object_dict.Set("str", "a");
  param_object_dict.Set("num", 1);
  base::Value param_object_value(std::move(param_object_dict));
  base::ListValue params_value;
  params_value.Append(param_object_value.Clone());
  std::optional<ap::AdditionalProperties::Params> params(
      ap::AdditionalProperties::Params::Create(params_value));
  EXPECT_TRUE(params.has_value());
  EXPECT_EQ(params->param_object.additional_properties, param_object_value);
}

TEST(JsonSchemaCompilerAdditionalPropertiesTest,
    ReturnAdditionalPropertiesResultCreate) {
  ap::ReturnAdditionalProperties::Results::ResultObject result_object;
  result_object.integer = 5;
  result_object.additional_properties["key"] = "value";

  base::ListValue expected;
  {
    base::DictValue dict;
    dict.Set("integer", 5);
    dict.Set("key", "value");
    expected.Append(std::move(dict));
  }

  EXPECT_EQ(expected,
            ap::ReturnAdditionalProperties::Results::Create(result_object));
}

TEST(JsonSchemaCompilerAdditionalPropertiesTest,
     AdditionalPropertiesMoveOnlyTypePopulate) {
  {
    base::ListValue items_list;
    items_list.Append(base::DictValue().Set("value", "first"));
    items_list.Append(base::DictValue().Set("value", "second"));

    base::DictValue type_dict;
    type_dict.Set("key", std::move(items_list));

    auto type = ap::AdditionalPropertiesMoveOnlyType::FromValue(type_dict);
    ASSERT_TRUE(type);
    ASSERT_EQ(1u, type->additional_properties.size());
    const auto it = type->additional_properties.find("key");
    ASSERT_NE(type->additional_properties.end(), it);
    ASSERT_EQ(2u, it->second.size());
    EXPECT_EQ("first", it->second[0].value);
    EXPECT_EQ("second", it->second[1].value);
  }
  {
    base::DictValue type_dict;
    type_dict.Set("key", "not_a_list");
    auto type = ap::AdditionalPropertiesMoveOnlyType::FromValue(type_dict);
    EXPECT_FALSE(type);
  }
}
