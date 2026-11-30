// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gl/gl_enums.h"

#include <GLES2/gl2.h>
#include <stddef.h>

#include <sstream>
#include <string_view>

#include "ui/gl/gl_enums_implementation_autogen.h"

namespace gl {

std::string GLEnums::GetStringEnum(uint32_t value) {
  for (size_t i = 0; i < kEnumValues.size(); ++i) {
    if (value == kEnumValues[i]) {
      size_t offset = kEnumNameOffsets[i];
      size_t next_offset = kEnumNameOffsets[i + 1];
      return std::string(
          std::string_view(kEnumStringPool, sizeof(kEnumStringPool) - 1)
              .substr(offset, next_offset - offset));
    }
  }
  std::stringstream ss;
  ss.fill('0');
  ss.width(value < 0x10000 ? 4 : 8);
  ss << std::hex << value;
  return "0x" + ss.str();
}

std::string GLEnums::GetStringError(uint32_t value) {
  if (value == GL_NONE)
    return "GL_NONE";
  return GetStringEnum(value);
}

std::string GLEnums::GetStringBool(uint32_t value) {
  return value ? "GL_TRUE" : "GL_FALSE";
}

}  // namespace gl
