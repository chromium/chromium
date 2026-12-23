// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_PUBLIC_JS_MESSAGING_SCRIPT_MESSAGE_VALUE_H_
#define IOS_WEB_PUBLIC_JS_MESSAGING_SCRIPT_MESSAGE_VALUE_H_

#include <Foundation/Foundation.h>

#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "base/compiler_specific.h"
#include "base/notreached.h"
#include "base/values.h"
#include "ios/web/public/js_messaging/script_message_dict_value.h"
#include "ios/web/public/js_messaging/script_message_list_value.h"

namespace web {

// A ScriptMessageValue is intended to encapsulate data that is sent from the
// Renderer process via JavaScript and lazily convert the data into a
// base::Value.
class ScriptMessageValue {
 public:
  ScriptMessageValue();
  ScriptMessageValue(ScriptMessageValue&&);
  ScriptMessageValue& operator=(ScriptMessageValue&&);
  // Deleted to prevent accidental copying.
  ScriptMessageValue(const ScriptMessageValue&) = delete;
  ScriptMessageValue& operator=(const ScriptMessageValue&) = delete;
  explicit ScriptMessageValue(std::string&& value);
  explicit ScriptMessageValue(std::string_view value);
  explicit ScriptMessageValue(std::u16string_view value);
  explicit ScriptMessageValue(int value);
  explicit ScriptMessageValue(double value);
  explicit ScriptMessageValue(bool value);
  explicit ScriptMessageValue(ScriptMessageDictValue value);
  explicit ScriptMessageValue(NSDictionary* value);
  explicit ScriptMessageValue(ScriptMessageListValue value);
  explicit ScriptMessageValue(NSArray* value);

  ~ScriptMessageValue();

  // Creates a copy of this value.
  ScriptMessageValue Clone() const;

  // Type checker functions.
  base::Value::Type type() const;

  // Accesses the underlying data structures, but fails with a `CHECK()` on a
  // type mismatch.
  const base::Value& GetValue() const;
  const ScriptMessageDictValue& GetDict() const;
  const ScriptMessageListValue& GetList() const;

  // Returns the stored dictionary if the type matches, or `nullptr` otherwise.
  const ScriptMessageDictValue* GetIfDict() const;
  // Returns the stored list if the type matches, or `nullptr` otherwise.
  const ScriptMessageListValue* GetIfList() const LIFETIME_BOUND;
  // Returns the stored string if the type matches, or `std::nullopt` otherwise.
  std::optional<std::string_view> GetIfStr() const LIFETIME_BOUND;

  // Copies all data stored in this object into a base::Value object.
  // TODO(crbug.com/514993435): This is a temporary function. It will be removed
  // once all JavaScriptFeature callsites use ScriptMessageValue.
  std::unique_ptr<base::Value> ConvertToValue() const;

 private:
  // The object ScriptMessageValue encapsulates.
  std::variant<std::monostate,
               base::Value,
               ScriptMessageDictValue,
               ScriptMessageListValue>
      data_;
};

}  // namespace web

#endif  // IOS_WEB_PUBLIC_JS_MESSAGING_SCRIPT_MESSAGE_VALUE_H_
