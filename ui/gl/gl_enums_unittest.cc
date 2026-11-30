// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gl/gl_enums.h"

#include <GLES2/gl2.h>

#include "testing/gtest/include/gtest/gtest.h"

namespace gl {
namespace {

TEST(GLEnumsTest, GetString) {
  // First, middle, and last entries in kEnumValues.
  EXPECT_EQ("GL_CLOSE_PATH_NV", GLEnums::GetStringEnum(0x00));
  EXPECT_EQ("GL_TEXTURE_2D", GLEnums::GetStringEnum(GL_TEXTURE_2D));
  EXPECT_EQ("GL_RGBA", GLEnums::GetStringEnum(GL_RGBA));
  EXPECT_EQ("GL_ALL_SHADER_BITS_EXT", GLEnums::GetStringEnum(0xFFFFFFFF));

  // Unknown values fall back to 4-digit or 8-digit hex.
  EXPECT_EQ("0xdead", GLEnums::GetStringEnum(0xDEAD));
  EXPECT_EQ("0xdeadbeef", GLEnums::GetStringEnum(0xDEADBEEF));

  EXPECT_EQ("GL_NONE", GLEnums::GetStringError(GL_NONE));
  EXPECT_EQ("GL_INVALID_ENUM", GLEnums::GetStringError(GL_INVALID_ENUM));

  EXPECT_EQ("GL_FALSE", GLEnums::GetStringBool(GL_FALSE));
  EXPECT_EQ("GL_TRUE", GLEnums::GetStringBool(GL_TRUE));
}

}  // namespace
}  // namespace gl
