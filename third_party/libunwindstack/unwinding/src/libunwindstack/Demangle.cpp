/*
 * Copyright (C) 2023 The Android Open Source Project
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

#include <cxxabi.h>
#include <stdlib.h>

#include <array>

#include <rustc_demangle.h>

#include <unwindstack/Demangle.h>

namespace unwindstack {

static std::string Demangle(const char* name, size_t length) {
  if (length < 2 || name[0] != '_') {
    return name;
  }

  if (name[1] == 'Z') {
    // Try to demangle C++ name.
    char* demangled_str =
        abi::__cxa_demangle(name, nullptr, nullptr, nullptr);
    return demangled_str != nullptr ? std::string(demangled_str) : name;
  }

  if (name[1] == 'R') {
    // Try to demangle rust name.
    // This uses the same buffer size as:
    // https://source.chromium.org/chromium/chromium/src/+/main:third_party/breakpad/breakpad/src/common/language.cc;l=186;drc=f5123d71965578abf905d6388a79a232597bb1eb
    std::array<char, 1 * 1024 * 1024> rustc_demangled;
    int success = rustc_demangle(name, rustc_demangled.data(),
                                 rustc_demangled.size());
    return success == 1 ? std::string(rustc_demangled.data()) : name;
  }

  return name;
}

std::string DemangleNameIfNeeded(const std::string& name) {
  // This is special, the Android linker has functions of the form __dl_XXX,
  // where the XX might be a mangled name. Try to demangle that part and
  // add the __dl_ back.
  static constexpr const char* dl_prefix = "__dl_";
  static constexpr size_t dl_prefix_len = std::char_traits<char>::length(dl_prefix);

  if (name.starts_with(dl_prefix)) {
    const char* function_name = name.c_str() + dl_prefix_len;
    size_t function_name_len = name.size() - dl_prefix_len;
    return dl_prefix + Demangle(function_name, function_name_len);
  }

  return Demangle(name.c_str(), name.size());
}

}  // namespace unwindstack
