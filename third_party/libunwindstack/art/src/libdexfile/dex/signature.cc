/*
 * Copyright (C) 2011 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "signature-inl.h"

#include <string.h>

#include <ostream>
#include <type_traits>

namespace art {

using dex::TypeList;

std::string Signature::ToString() const {
  if (dex_file_ == nullptr) {
    CHECK(proto_id_ == nullptr);
    return "<no signature>";
  }
  const TypeList* params = dex_file_->GetProtoParameters(*proto_id_);
  std::string result;
  if (params == nullptr) {
    result += "()";
  } else {
    result += "(";
    for (uint32_t i = 0; i < params->Size(); ++i) {
      result += dex_file_->GetTypeDescriptorView(params->GetTypeItem(i).type_idx_);
    }
    result += ")";
  }
  result += dex_file_->GetTypeDescriptorView(proto_id_->return_type_idx_);
  return result;
}

uint32_t Signature::GetNumberOfParameters() const {
  const TypeList* params = dex_file_->GetProtoParameters(*proto_id_);
  return (params != nullptr) ? params->Size() : 0;
}

bool Signature::IsVoid() const {
  const char* return_type = dex_file_->GetReturnTypeDescriptor(*proto_id_);
  return strcmp(return_type, "V") == 0;
}

bool Signature::operator==(std::string_view rhs) const {
  if (dex_file_ == nullptr) {
    return false;
  }
  std::string_view tail(rhs);
  if (!tail.starts_with("(")) {
    return false;  // Invalid signature
  }
  tail.remove_prefix(1);  // "(";
  const TypeList* params = dex_file_->GetProtoParameters(*proto_id_);
  if (params != nullptr) {
    for (uint32_t i = 0; i < params->Size(); ++i) {
      std::string_view param = dex_file_->GetTypeDescriptorView(params->GetTypeItem(i).type_idx_);
      if (!tail.starts_with(param)) {
        return false;
      }
      tail.remove_prefix(param.length());
    }
  }
  if (!tail.starts_with(")")) {
    return false;
  }
  tail.remove_prefix(1);  // ")";
  return tail == dex_file_->GetTypeDescriptorView(proto_id_->return_type_idx_);
}

bool Signature::StartsWith(std::string_view rhs) const {
  if (dex_file_ == nullptr) {
    return false;
  }
  std::string_view tail(rhs);
  if (tail.empty()) {
    return true;
  }
  // The signature must start with '(' if rhs is not empty.
  if (!tail.starts_with("(")) {
    return false;
  }
  tail.remove_prefix(1);
  if (tail.empty()) {
    return true;
  }

  // Iterate over parameter types and match them against the prefix.
  const TypeList* params = dex_file_->GetProtoParameters(*proto_id_);
  if (params != nullptr) {
    for (uint32_t i = 0; i < params->Size(); ++i) {
      std::string_view param = dex_file_->GetTypeDescriptorView(params->GetTypeItem(i).type_idx_);
      if (tail.starts_with(param)) {
        // The parameter matches fully, consume it from the prefix and continue.
        tail.remove_prefix(param.length());
        if (tail.empty()) {
          return true;
        }
      } else {
        // The parameter does not match fully. It's only a prefix match if the
        // remaining part of the prefix (`tail`) is itself a prefix of the parameter.
        return param.starts_with(tail);
      }
    }
  }

  // We have consumed all parameter types. Now we expect ')' followed by the return type.
  if (!tail.starts_with(")")) {
    return false;
  }
  tail.remove_prefix(1);
  if (tail.empty()) {
    return true;
  }

  // Check if the remaining part of the prefix matches the return type.
  std::string_view return_type = dex_file_->GetTypeDescriptorView(proto_id_->return_type_idx_);
  return return_type.starts_with(tail);
}

std::ostream& operator<<(std::ostream& os, const Signature& sig) {
  return os << sig.ToString();
}

}  // namespace art
