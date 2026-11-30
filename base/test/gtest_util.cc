// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/gtest_util.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <string_view>

#include "base/files/file_path.h"
#include "base/json/json_file_value_serializer.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/test/values_test_util.h"
#include "base/types/expected_macros.h"
#include "base/values.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base {

TestIdentifier::TestIdentifier() = default;

TestIdentifier::TestIdentifier(const TestIdentifier& other) = default;

TestIdentifier::TestIdentifier(TestIdentifier&& other) noexcept = default;

TestIdentifier& TestIdentifier::operator=(const TestIdentifier& other) =
    default;

TestIdentifier& TestIdentifier::operator=(TestIdentifier&& other) noexcept =
    default;

std::string FormatFullTestName(std::string_view test_case_name,
                               std::string_view test_name) {
  return base::StrCat({test_case_name, ".", test_name});
}

std::string TestNameWithoutDisabledPrefix(const std::string& full_test_name) {
  std::string test_name_no_disabled(full_test_name);
  ReplaceSubstringsAfterOffset(&test_name_no_disabled, 0, "DISABLED_", "");
  return test_name_no_disabled;
}

std::vector<TestIdentifier> GetCompiledInTests() {
  testing::UnitTest* const unit_test = testing::UnitTest::GetInstance();

  std::vector<TestIdentifier> tests;
  tests.reserve(static_cast<size_t>(unit_test->total_test_count()));
  for (int i = 0; i < unit_test->total_test_suite_count(); ++i) {
    const testing::TestSuite* test_suite = unit_test->GetTestSuite(i);
    for (int j = 0; j < test_suite->total_test_count(); ++j) {
      const testing::TestInfo* test_info = test_suite->GetTestInfo(j);
      TestIdentifier test_data;
      test_data.test_case_name = test_suite->name();
      test_data.test_name = test_info->name();
      test_data.file = test_info->file();
      test_data.line = test_info->line();
      tests.push_back(std::move(test_data));
    }
  }
  return tests;
}

bool WriteCompiledInTestsToFile(const FilePath& path) {
  std::vector<TestIdentifier> tests(GetCompiledInTests());

  ListValue storage;
  for (const TestIdentifier& i : tests) {
    DictValue test_info;
    test_info.Set("test_case_name", i.test_case_name);
    test_info.Set("test_name", i.test_name);
    test_info.Set("file", i.file);
    test_info.Set("line", i.line);
    storage.Append(std::move(test_info));
  }

  return base::test::WriteJsonFile(path, storage).has_value();
}

bool ReadTestNamesFromFile(const FilePath& path,
                           std::vector<TestIdentifier>* output) {
  JSONFileValueDeserializer deserializer(path);
  int error_code = 0;
  std::string error_message;
  std::unique_ptr<Value> value =
      deserializer.Deserialize(&error_code, &error_message);
  if (!value.get()) {
    return false;
  }

  if (!value->is_list()) {
    return false;
  }

  std::vector<TestIdentifier> result;
  for (const Value& item : value->GetList()) {
    if (!item.is_dict()) {
      return false;
    }

    const DictValue& dict = item.GetDict();
    ASSIGN_OR_RETURN(std::string_view test_case_name,
                     dict.FindStr("test_case_name"), false);
    if (!IsStringASCII(test_case_name)) {
      return false;
    }

    ASSIGN_OR_RETURN(std::string_view test_name, dict.FindStr("test_name"),
                     false);
    if (!IsStringASCII(test_name)) {
      return false;
    }

    ASSIGN_OR_RETURN(std::string_view file, dict.FindStr("file"), false);
    if (!IsStringASCII(file)) {
      return false;
    }

    std::optional<int> line = dict.FindInt("line");
    if (!line.has_value()) {
      return false;
    }

    TestIdentifier test_data;
    test_data.test_case_name = test_case_name;
    test_data.test_name = test_name;
    test_data.file = file;
    test_data.line = *line;
    result.push_back(test_data);
  }

  output->swap(result);
  return true;
}

}  // namespace base
