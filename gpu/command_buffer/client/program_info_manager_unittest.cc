// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/client/program_info_manager.h"

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <memory>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/test/gtest_util.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

uint32_t ComputeOffset(const void* start, const void* position) {
  return static_cast<const uint8_t*>(position) -
         static_cast<const uint8_t*>(start);
}

const GLuint kClientProgramId = 321;

}  // namespace anonymous

namespace gpu {
namespace gles2 {

class ProgramInfoManagerTest : public testing::Test {
 public:
  ProgramInfoManagerTest() = default;
  ~ProgramInfoManagerTest() override = default;

 protected:
  typedef ProgramInfoManager::Program Program;

  struct ProgramES2Data {
    // TODO(zmo): Also add attrib data.
    ProgramInfoHeader header;
    std::array<ProgramInput, 2> uniforms;
    int32_t uniform_loc0[1];
    int32_t uniform_loc1[2];
    char uniform_name0[4];
    char uniform_name1[8];
  };

  struct UniformBlocksData {
    UniformBlocksHeader header;
    std::array<UniformBlockInfo, 2> entry;
    char name0[4];
    uint32_t indices0[2];
    char name1[8];
    uint32_t indices1[1];
  };

  struct UniformsES3Data {
    UniformsES3Header header;
    std::array<UniformES3Info, 2> entry;
  };

  struct TransformFeedbackVaryingsData {
    TransformFeedbackVaryingsHeader header;
    std::array<TransformFeedbackVaryingInfo, 2> entry;
    char name0[4];
    char name1[8];
  };

  void SetUp() override {
    program_info_manager_ = std::make_unique<ProgramInfoManager>();
    program_info_manager_->CreateInfo(kClientProgramId);
    {
      base::AutoLock auto_lock(program_info_manager_->lock_);
      program_ = program_info_manager_->GetProgramInfo(
          nullptr, kClientProgramId, ProgramInfoManager::kNone);
      ASSERT_TRUE(program_ != nullptr);
    }
  }

  void TearDown() override {}

  void SetupProgramES2Data(ProgramES2Data* data) {
    // The names needs to be of size 4*k-1 to avoid padding in the struct Data.
    // This is a testing only problem.
    const char* kName[] = { "cow", "bull[0]" };
    data->header.link_status = 1;
    data->header.num_attribs = 0;
    data->header.num_uniforms = 2;
    data->header.info_log_offset = 0;
    data->header.info_log_length = 0;
    data->uniforms[0].type = GL_FLOAT;
    data->uniforms[0].size = 1;
    data->uniforms[0].location_offset =
        ComputeOffset(data, &data->uniform_loc0);
    data->uniforms[0].name_offset =
        ComputeOffset(data, &data->uniform_name0);
    data->uniforms[0].name_length = strlen(kName[0]);
    data->uniforms[1].type = GL_FLOAT_VEC4;
    data->uniforms[1].size = 2;
    data->uniforms[1].location_offset =
        ComputeOffset(data, &data->uniform_loc1);
    data->uniforms[1].name_offset =
        ComputeOffset(data, &data->uniform_name1);
    data->uniforms[1].name_length = strlen(kName[1]);
    data->uniform_loc0[0] = 1;
    data->uniform_loc1[0] = 2;
    data->uniform_loc1[1] = 3;
    UNSAFE_TODO(
        memcpy(data->uniform_name0, kName[0], std::size(data->uniform_name0)));
    UNSAFE_TODO(
        memcpy(data->uniform_name1, kName[1], std::size(data->uniform_name1)));
  }

  void SetupUniformBlocksData(UniformBlocksData* data) {
    // The names needs to be of size 4*k-1 to avoid padding in the struct Data.
    // This is a testing only problem.
    const char* kName[] = { "cow", "chicken" };
    const uint32_t kIndices0[] = { 1, 2 };
    const uint32_t kIndices1[] = { 3 };
    const uint32_t* kIndices[] = { kIndices0, kIndices1 };
    data->header.num_uniform_blocks = 2;
    data->entry[0].binding = 0;
    data->entry[0].data_size = 8;
    data->entry[0].name_offset = ComputeOffset(data, data->name0);
    data->entry[0].name_length = std::size(data->name0);
    data->entry[0].active_uniforms = std::size(data->indices0);
    data->entry[0].active_uniform_offset = ComputeOffset(data, data->indices0);
    data->entry[0].referenced_by_vertex_shader = static_cast<uint32_t>(true);
    data->entry[0].referenced_by_fragment_shader = static_cast<uint32_t>(false);
    data->entry[1].binding = 1;
    data->entry[1].data_size = 4;
    data->entry[1].name_offset = ComputeOffset(data, data->name1);
    data->entry[1].name_length = std::size(data->name1);
    data->entry[1].active_uniforms = std::size(data->indices1);
    data->entry[1].active_uniform_offset = ComputeOffset(data, data->indices1);
    data->entry[1].referenced_by_vertex_shader = static_cast<uint32_t>(false);
    data->entry[1].referenced_by_fragment_shader = static_cast<uint32_t>(true);
    UNSAFE_TODO(memcpy(data->name0, kName[0], std::size(data->name0)));
    data->indices0[0] = kIndices[0][0];
    data->indices0[1] = UNSAFE_TODO(kIndices[0][1]);
    UNSAFE_TODO(memcpy(data->name1, kName[1], std::size(data->name1)));
    data->indices1[0] = kIndices[1][0];
  }

  void SetupUniformsES3Data(UniformsES3Data* data) {
    data->header.num_uniforms = 2;
    data->entry[0].block_index = 1;
    data->entry[0].offset = 2;
    data->entry[0].array_stride = 3;
    data->entry[0].matrix_stride = 4;
    data->entry[0].is_row_major = 0;
    data->entry[1].block_index = 5;
    data->entry[1].offset = 6;
    data->entry[1].array_stride = 7;
    data->entry[1].matrix_stride = 8;
    data->entry[1].is_row_major = 1;
  }

  void SetupTransformFeedbackVaryingsData(TransformFeedbackVaryingsData* data) {
    // The names needs to be of size 4*k-1 to avoid padding in the struct Data.
    // This is a testing only problem.
    const char* kName[] = { "cow", "chicken" };
    data->header.transform_feedback_buffer_mode = GL_SEPARATE_ATTRIBS;
    data->header.num_transform_feedback_varyings = 2;
    data->entry[0].size = 1;
    data->entry[0].type = GL_FLOAT_VEC2;
    data->entry[0].name_offset = ComputeOffset(data, data->name0);
    data->entry[0].name_length = std::size(data->name0);
    data->entry[1].size = 2;
    data->entry[1].type = GL_FLOAT;
    data->entry[1].name_offset = ComputeOffset(data, data->name1);
    data->entry[1].name_length = std::size(data->name1);
    UNSAFE_TODO(memcpy(data->name0, kName[0], std::size(data->name0)));
    UNSAFE_TODO(memcpy(data->name1, kName[1], std::size(data->name1)));
  }

  std::unique_ptr<ProgramInfoManager> program_info_manager_;
  raw_ptr<Program> program_;
};

TEST_F(ProgramInfoManagerTest, UpdateES2) {
  ProgramES2Data data;
  SetupProgramES2Data(&data);
  const auto kNames =
      std::to_array<std::string>({data.uniform_name0, data.uniform_name1});
  auto kLocs =
      std::to_array<const int32_t*>({data.uniform_loc0, data.uniform_loc1});
  std::vector<int8_t> result(sizeof(data));
  UNSAFE_TODO(memcpy(&result[0], &data, sizeof(data)));
  EXPECT_FALSE(program_->IsCached(ProgramInfoManager::kES2));
  program_->UpdateES2(result);
  EXPECT_TRUE(program_->IsCached(ProgramInfoManager::kES2));

  GLint params = 0;
  EXPECT_TRUE(program_->GetProgramiv(GL_LINK_STATUS, &params));
  EXPECT_TRUE(params);

  params = 0;
  EXPECT_TRUE(program_->GetProgramiv(GL_ACTIVE_ATTRIBUTES, &params));
  EXPECT_EQ(data.header.num_attribs, static_cast<uint32_t>(params));
  params = 0;
  EXPECT_TRUE(program_->GetProgramiv(GL_ACTIVE_ATTRIBUTE_MAX_LENGTH, &params));
  EXPECT_EQ(0, params);

  params = 0;
  EXPECT_TRUE(program_->GetProgramiv(GL_ACTIVE_UNIFORMS, &params));
  EXPECT_EQ(data.header.num_uniforms, static_cast<uint32_t>(params));
  GLint active_uniform_max_length = 0;
  EXPECT_TRUE(program_->GetProgramiv(
      GL_ACTIVE_UNIFORM_MAX_LENGTH, &active_uniform_max_length));

  for (uint32_t ii = 0; ii < data.header.num_uniforms; ++ii) {
    const Program::UniformInfo* info = program_->GetUniformInfo(ii);
    EXPECT_TRUE(info != nullptr);
    EXPECT_EQ(data.uniforms[ii].type, info->type);
    EXPECT_EQ(data.uniforms[ii].size, info->size);
    EXPECT_LT(kNames[0].length(),
              static_cast<size_t>(active_uniform_max_length));
    EXPECT_EQ(kNames[ii], info->name);
    EXPECT_EQ(kNames[ii].back() == ']', info->is_array);
    EXPECT_EQ(data.uniforms[ii].size,
              static_cast<int32_t>(info->element_locations.size()));
    for (int32_t uu = 0; uu < data.uniforms[ii].size; ++uu) {
      UNSAFE_TODO(EXPECT_EQ(kLocs[ii][uu], info->element_locations[uu]));
    }
  }
}

TEST_F(ProgramInfoManagerTest, UpdateES3UniformBlocks) {
  UniformBlocksData data;
  SetupUniformBlocksData(&data);
  const auto kName = std::to_array<std::string>({data.name0, data.name1});
  auto kIndices =
      std::to_array<const uint32_t*>({data.indices0, data.indices1});
  std::vector<int8_t> result(sizeof(data));
  UNSAFE_TODO(memcpy(&result[0], &data, sizeof(data)));
  EXPECT_FALSE(program_->IsCached(ProgramInfoManager::kES3UniformBlocks));
  program_->UpdateES3UniformBlocks(result);
  EXPECT_TRUE(program_->IsCached(ProgramInfoManager::kES3UniformBlocks));

  GLint uniform_block_count = 0;
  EXPECT_TRUE(program_->GetProgramiv(
      GL_ACTIVE_UNIFORM_BLOCKS, &uniform_block_count));
  EXPECT_EQ(data.header.num_uniform_blocks,
            static_cast<uint32_t>(uniform_block_count));
  GLint max_name_length = 0;
  EXPECT_TRUE(program_->GetProgramiv(
      GL_ACTIVE_UNIFORM_BLOCK_MAX_NAME_LENGTH, &max_name_length));
  for (uint32_t ii = 0; ii < data.header.num_uniform_blocks; ++ii) {
    EXPECT_EQ(ii, program_->GetUniformBlockIndex(kName[ii]));
    const Program::UniformBlock* info = program_->GetUniformBlock(ii);
    EXPECT_TRUE(info != nullptr);
    EXPECT_EQ(data.entry[ii].binding, info->binding);
    EXPECT_EQ(data.entry[ii].data_size, info->data_size);
    EXPECT_EQ(data.entry[ii].active_uniforms,
              info->active_uniform_indices.size());
    for (uint32_t uu = 0; uu < data.entry[ii].active_uniforms; ++uu) {
      UNSAFE_TODO(
          EXPECT_EQ(kIndices[ii][uu], info->active_uniform_indices[uu]));
    }
    EXPECT_EQ(data.entry[ii].referenced_by_vertex_shader,
              static_cast<GLboolean>(info->referenced_by_vertex_shader));
    EXPECT_EQ(data.entry[ii].referenced_by_fragment_shader,
              static_cast<GLboolean>(info->referenced_by_fragment_shader));
    EXPECT_EQ(kName[ii], info->name);
    EXPECT_GE(max_name_length, static_cast<GLint>(info->name.size()) + 1);
  }

  EXPECT_EQ(GL_INVALID_INDEX, program_->GetUniformBlockIndex("BadName"));
  EXPECT_EQ(nullptr, program_->GetUniformBlock(data.header.num_uniform_blocks));
}

TEST_F(ProgramInfoManagerTest, UpdateES3TransformFeedbackVaryings) {
  TransformFeedbackVaryingsData data;
  SetupTransformFeedbackVaryingsData(&data);
  const auto kName = std::to_array<std::string>({data.name0, data.name1});
  std::vector<int8_t> result(sizeof(data));
  UNSAFE_TODO(memcpy(&result[0], &data, sizeof(data)));
  EXPECT_FALSE(program_->IsCached(
      ProgramInfoManager::kES3TransformFeedbackVaryings));
  program_->UpdateES3TransformFeedbackVaryings(result);
  EXPECT_TRUE(program_->IsCached(
      ProgramInfoManager::kES3TransformFeedbackVaryings));

  GLint transform_feedback_buffer_mode = 0;
  EXPECT_TRUE(program_->GetProgramiv(
      GL_TRANSFORM_FEEDBACK_BUFFER_MODE, &transform_feedback_buffer_mode));
  EXPECT_EQ(data.header.transform_feedback_buffer_mode,
            static_cast<uint32_t>(transform_feedback_buffer_mode));
  GLint transform_feedback_varying_count = 0;
  EXPECT_TRUE(program_->GetProgramiv(
      GL_TRANSFORM_FEEDBACK_VARYINGS, &transform_feedback_varying_count));
  EXPECT_EQ(data.header.num_transform_feedback_varyings,
            static_cast<uint32_t>(transform_feedback_varying_count));
  GLint max_name_length = 0;
  EXPECT_TRUE(program_->GetProgramiv(
      GL_TRANSFORM_FEEDBACK_VARYING_MAX_LENGTH, &max_name_length));
  for (uint32_t ii = 0; ii < data.header.num_transform_feedback_varyings;
       ++ii) {
    const Program::TransformFeedbackVarying* varying =
        program_->GetTransformFeedbackVarying(ii);
    EXPECT_TRUE(varying != nullptr);
    EXPECT_EQ(data.entry[ii].size, static_cast<uint32_t>(varying->size));
    EXPECT_EQ(data.entry[ii].type, varying->type);
    EXPECT_EQ(kName[ii], varying->name);
    EXPECT_GE(max_name_length, static_cast<GLint>(varying->name.size()) + 1);
  }
  EXPECT_EQ(nullptr, program_->GetTransformFeedbackVarying(
                         data.header.num_transform_feedback_varyings));
}

TEST_F(ProgramInfoManagerTest, GetUniformBlockIndexCached) {
  UniformBlocksData data;
  SetupUniformBlocksData(&data);
  std::vector<int8_t> result(sizeof(data));
  UNSAFE_TODO(memcpy(&result[0], &data, sizeof(data)));
  program_->UpdateES3UniformBlocks(result);

  EXPECT_EQ(0u, program_info_manager_->GetUniformBlockIndex(
                    nullptr, kClientProgramId, data.name0));
  EXPECT_EQ(1u, program_info_manager_->GetUniformBlockIndex(
                    nullptr, kClientProgramId, data.name1));
  EXPECT_EQ(GL_INVALID_INDEX, program_info_manager_->GetUniformBlockIndex(
                                  nullptr, kClientProgramId, "BadName"));
}

TEST_F(ProgramInfoManagerTest, GetActiveUniformBlockNameCached) {
  UniformBlocksData data;
  SetupUniformBlocksData(&data);
  std::vector<int8_t> result(sizeof(data));
  UNSAFE_TODO(memcpy(&result[0], &data, sizeof(data)));
  program_->UpdateES3UniformBlocks(result);

  GLsizei buf_size = std::max(strlen(data.name0), strlen(data.name1)) + 1;
  std::vector<char> buffer(buf_size);
  GLsizei length = 0;
  EXPECT_EQ(true,
            program_info_manager_->GetActiveUniformBlockName(
                nullptr, kClientProgramId, 0, buf_size, &length, &buffer[0]));
  EXPECT_EQ(static_cast<GLsizei>(strlen(data.name0)), length);
  EXPECT_STREQ(data.name0, &buffer[0]);

  EXPECT_EQ(true,
            program_info_manager_->GetActiveUniformBlockName(
                nullptr, kClientProgramId, 1, buf_size, &length, &buffer[0]));
  EXPECT_EQ(static_cast<GLsizei>(strlen(data.name1)), length);
  EXPECT_STREQ(data.name1, &buffer[0]);

  // Test length == nullptr.
  EXPECT_EQ(true,
            program_info_manager_->GetActiveUniformBlockName(
                nullptr, kClientProgramId, 0, buf_size, nullptr, &buffer[0]));
  EXPECT_STREQ(data.name0, &buffer[0]);

  // Test buffer == nullptr.
  EXPECT_EQ(true,
            program_info_manager_->GetActiveUniformBlockName(
                nullptr, kClientProgramId, 0, buf_size, &length, nullptr));
  EXPECT_EQ(0, length);

  // Test buf_size smaller than string size.
  buf_size = strlen(data.name0);
  EXPECT_EQ(true,
            program_info_manager_->GetActiveUniformBlockName(
                nullptr, kClientProgramId, 0, buf_size, &length, &buffer[0]));
  EXPECT_EQ(buf_size, length + 1);
  EXPECT_STREQ(std::string(data.name0).substr(0, length).c_str(), &buffer[0]);
}

TEST_F(ProgramInfoManagerTest, GetActiveUniformBlockivCached) {
  UniformBlocksData data;
  SetupUniformBlocksData(&data);
  std::vector<int8_t> result(sizeof(data));
  UNSAFE_TODO(memcpy(&result[0], &data, sizeof(data)));
  program_->UpdateES3UniformBlocks(result);
  auto kName = std::to_array<const char*>({data.name0, data.name1});
  const std::array<base::span<const uint32_t>, 2> kIndices = {data.indices0,
                                                              data.indices1};

  for (uint32_t ii = 0; ii < data.header.num_uniform_blocks; ++ii) {
    ASSERT_GE(2u, data.entry[ii].active_uniforms);
    std::array<GLint, 2> params;
    EXPECT_TRUE(program_info_manager_->GetActiveUniformBlockiv(
        nullptr, kClientProgramId, ii, GL_UNIFORM_BLOCK_BINDING,
        params.data()));
    EXPECT_EQ(data.entry[ii].binding, static_cast<uint32_t>(params[0]));

    EXPECT_TRUE(program_info_manager_->GetActiveUniformBlockiv(
        nullptr, kClientProgramId, ii, GL_UNIFORM_BLOCK_DATA_SIZE,
        params.data()));
    EXPECT_EQ(data.entry[ii].data_size, static_cast<uint32_t>(params[0]));

    EXPECT_TRUE(program_info_manager_->GetActiveUniformBlockiv(
        nullptr, kClientProgramId, ii, GL_UNIFORM_BLOCK_NAME_LENGTH,
        params.data()));
    EXPECT_EQ(strlen(kName[ii]) + 1, static_cast<uint32_t>(params[0]));

    EXPECT_TRUE(program_info_manager_->GetActiveUniformBlockiv(
        nullptr, kClientProgramId, ii, GL_UNIFORM_BLOCK_ACTIVE_UNIFORMS,
        params.data()));
    EXPECT_EQ(data.entry[ii].active_uniforms, static_cast<uint32_t>(params[0]));

    EXPECT_TRUE(program_info_manager_->GetActiveUniformBlockiv(
        nullptr, kClientProgramId, ii, GL_UNIFORM_BLOCK_ACTIVE_UNIFORM_INDICES,
        params.data()));
    for (uint32_t uu = 0; uu < data.entry[ii].active_uniforms; ++uu) {
      EXPECT_EQ(kIndices[ii][uu], static_cast<uint32_t>(params[uu]));
    }

    EXPECT_TRUE(program_info_manager_->GetActiveUniformBlockiv(
        nullptr, kClientProgramId, ii,
        GL_UNIFORM_BLOCK_REFERENCED_BY_VERTEX_SHADER, params.data()));
    EXPECT_EQ(data.entry[ii].referenced_by_vertex_shader,
              static_cast<uint32_t>(params[0]));

    EXPECT_TRUE(program_info_manager_->GetActiveUniformBlockiv(
        nullptr, kClientProgramId, ii,
        GL_UNIFORM_BLOCK_REFERENCED_BY_FRAGMENT_SHADER, params.data()));
    EXPECT_EQ(data.entry[ii].referenced_by_fragment_shader,
              static_cast<uint32_t>(params[0]));
  }
}

TEST_F(ProgramInfoManagerTest, GetTransformFeedbackVaryingCached) {
  TransformFeedbackVaryingsData data;
  SetupTransformFeedbackVaryingsData(&data);
  std::vector<int8_t> result(sizeof(data));
  UNSAFE_TODO(memcpy(&result[0], &data, sizeof(data)));
  program_->UpdateES3TransformFeedbackVaryings(result);
  auto kName = std::to_array<const char*>({data.name0, data.name1});
  GLsizei buf_size = std::max(strlen(kName[0]), strlen(kName[1])) + 1;
  for (uint32_t ii = 0; ii < data.header.num_transform_feedback_varyings;
       ++ii) {
    std::vector<char> buffer(buf_size);
    GLsizei length = 0;
    GLsizei size = 0;
    GLenum type = 0;
    EXPECT_EQ(true, program_info_manager_->GetTransformFeedbackVarying(
                        nullptr, kClientProgramId, ii, buf_size, &length, &size,
                        &type, &buffer[0]));
    EXPECT_EQ(data.entry[ii].size, static_cast<uint32_t>(size));
    EXPECT_EQ(data.entry[ii].type, static_cast<uint32_t>(type));
    EXPECT_STREQ(kName[ii], &buffer[0]);
    EXPECT_EQ(strlen(kName[ii]), static_cast<size_t>(length));
  }
}

TEST_F(ProgramInfoManagerTest, GetUniformIndices) {
  ProgramES2Data data;
  SetupProgramES2Data(&data);
  std::vector<int8_t> result(sizeof(data));
  UNSAFE_TODO(memcpy(&result[0], &data, sizeof(data)));
  program_->UpdateES2(result);

  {  // Original order.
    const std::array kNames = {data.uniform_name0, data.uniform_name1};
    const auto kIndices = std::to_array<GLuint>({0, 1});
    const GLsizei kCount = 2;
    std::array<GLuint, kCount> indices;
    EXPECT_TRUE(program_info_manager_->GetUniformIndices(
        nullptr, kClientProgramId, kCount, kNames.data(), indices.data()));
    for (GLsizei ii = 0; ii < kCount; ++ii) {
      EXPECT_EQ(kIndices[ii], indices[ii]);
    }
  }

  {  // Switched order.
    const std::array kNames = {data.uniform_name1, data.uniform_name0};
    const auto kIndices = std::to_array<GLuint>({1, 0});
    const GLsizei kCount = 2;
    std::array<GLuint, kCount> indices;
    EXPECT_TRUE(program_info_manager_->GetUniformIndices(
        nullptr, kClientProgramId, kCount, kNames.data(), indices.data()));
    for (GLsizei ii = 0; ii < kCount; ++ii) {
      EXPECT_EQ(kIndices[ii], indices[ii]);
    }
  }

  {  // With bad names.
    const std::array<const char*, 2> kNames = {data.uniform_name1, "BadName"};
    const auto kIndices = std::to_array<GLuint>({1, GL_INVALID_INDEX});
    const GLsizei kCount = 2;
    std::array<GLuint, kCount> indices;
    EXPECT_TRUE(program_info_manager_->GetUniformIndices(
        nullptr, kClientProgramId, kCount, kNames.data(), indices.data()));
    for (GLsizei ii = 0; ii < kCount; ++ii) {
      EXPECT_EQ(kIndices[ii], indices[ii]);
    }
  }

  {  // Both "foo" and "foo[0]" are considered valid names for an array,
     // but not "foo[1]".
    const std::array kNames = {"bull", "bull[0]", "bull[1]"};
    const auto kIndices = std::to_array<GLuint>({1, 1, GL_INVALID_INDEX});
    const GLsizei kCount = 3;
    std::array<GLuint, kCount> indices;
    EXPECT_TRUE(program_info_manager_->GetUniformIndices(
        nullptr, kClientProgramId, kCount, kNames.data(), indices.data()));
    for (GLsizei ii = 0; ii < kCount; ++ii) {
      EXPECT_EQ(kIndices[ii], indices[ii]);
    }
  }
}

TEST_F(ProgramInfoManagerTest, GetActiveUniformsivCached) {
  // ES3 only parameters.
  UniformsES3Data data_es3;
  SetupUniformsES3Data(&data_es3);
  std::vector<int8_t> result(sizeof(data_es3));
  UNSAFE_TODO(memcpy(&result[0], &data_es3, sizeof(data_es3)));
  EXPECT_FALSE(program_->IsCached(ProgramInfoManager::kES3Uniformsiv));
  program_->UpdateES3Uniformsiv(result);
  EXPECT_TRUE(program_->IsCached(ProgramInfoManager::kES3Uniformsiv));

  uint32_t count = data_es3.header.num_uniforms;
  std::vector<GLuint> indices(count);
  for (uint32_t ii = 0; ii < count; ++ii) {
    indices[ii] = ii;
  }
  std::vector<GLint> block_index(count);
  EXPECT_TRUE(program_info_manager_->GetActiveUniformsiv(
      nullptr, kClientProgramId, static_cast<GLsizei>(count), &indices[0],
      GL_UNIFORM_BLOCK_INDEX, &block_index[0]));
  std::vector<GLint> offset(count);
  EXPECT_TRUE(program_info_manager_->GetActiveUniformsiv(
      nullptr, kClientProgramId, static_cast<GLsizei>(count), &indices[0],
      GL_UNIFORM_OFFSET, &offset[0]));
  std::vector<GLint> array_stride(count);
  EXPECT_TRUE(program_info_manager_->GetActiveUniformsiv(
      nullptr, kClientProgramId, static_cast<GLsizei>(count), &indices[0],
      GL_UNIFORM_ARRAY_STRIDE, &array_stride[0]));
  std::vector<GLint> matrix_stride(count);
  EXPECT_TRUE(program_info_manager_->GetActiveUniformsiv(
      nullptr, kClientProgramId, static_cast<GLsizei>(count), &indices[0],
      GL_UNIFORM_MATRIX_STRIDE, &matrix_stride[0]));
  std::vector<GLint> is_row_major(count);
  EXPECT_TRUE(program_info_manager_->GetActiveUniformsiv(
      nullptr, kClientProgramId, static_cast<GLsizei>(count), &indices[0],
      GL_UNIFORM_IS_ROW_MAJOR, &is_row_major[0]));

  for (uint32_t ii = 0; ii < count; ++ii) {
    EXPECT_EQ(data_es3.entry[ii].block_index, block_index[ii]);
    EXPECT_EQ(data_es3.entry[ii].offset, offset[ii]);
    EXPECT_EQ(data_es3.entry[ii].array_stride, array_stride[ii]);
    EXPECT_EQ(data_es3.entry[ii].matrix_stride, matrix_stride[ii]);
    EXPECT_EQ(data_es3.entry[ii].is_row_major, is_row_major[ii]);
  }

  // ES2 parameters.
  ProgramES2Data data_es2;
  SetupProgramES2Data(&data_es2);
  result.resize(sizeof(data_es2));
  UNSAFE_TODO(memcpy(&result[0], &data_es2, sizeof(data_es2)));
  EXPECT_FALSE(program_->IsCached(ProgramInfoManager::kES2));
  program_->UpdateES2(result);
  EXPECT_TRUE(program_->IsCached(ProgramInfoManager::kES2));

  std::vector<GLint> size(count);
  EXPECT_TRUE(program_info_manager_->GetActiveUniformsiv(
      nullptr, kClientProgramId, static_cast<GLsizei>(count), &indices[0],
      GL_UNIFORM_SIZE, &size[0]));
  std::vector<GLint> type(count);
  EXPECT_TRUE(program_info_manager_->GetActiveUniformsiv(
      nullptr, kClientProgramId, static_cast<GLsizei>(count), &indices[0],
      GL_UNIFORM_TYPE, &type[0]));
  std::vector<GLint> name_length(count);
  EXPECT_TRUE(program_info_manager_->GetActiveUniformsiv(
      nullptr, kClientProgramId, static_cast<GLsizei>(count), &indices[0],
      GL_UNIFORM_NAME_LENGTH, &name_length[0]));

  for (uint32_t ii = 0; ii < count; ++ii) {
    EXPECT_EQ(data_es2.uniforms[ii].size, size[ii]);
    EXPECT_EQ(data_es2.uniforms[ii].type, static_cast<uint32_t>(type[ii]));
    EXPECT_EQ(data_es2.uniforms[ii].name_length + 1,
              static_cast<uint32_t>(name_length[ii]));
  }
}

// ES2 uniform parameters must not be read when the cached ES2 info does not
// match the ES3 uniform count that `indices` were validated against.
TEST_F(ProgramInfoManagerTest, GetUniformsivChecksES2MatchesES3Count) {
  UniformsES3Data data_es3;
  SetupUniformsES3Data(&data_es3);
  std::vector<int8_t> result(sizeof(data_es3));
  base::as_writable_byte_span(result).copy_from(
      base::byte_span_from_ref(data_es3));
  program_->UpdateES3Uniformsiv(result);
  ASSERT_TRUE(program_->IsCached(ProgramInfoManager::kES3Uniformsiv));
  ASSERT_FALSE(program_->IsCached(ProgramInfoManager::kES2));

  const uint32_t count = data_es3.header.num_uniforms;
  ASSERT_GT(count, 0u);
  std::vector<GLuint> indices(count);
  for (uint32_t ii = 0; ii < count; ++ii) {
    indices[ii] = ii;
  }
  std::vector<GLint> params(count);
  for (GLenum pname :
       {GL_UNIFORM_SIZE, GL_UNIFORM_TYPE, GL_UNIFORM_NAME_LENGTH}) {
    EXPECT_CHECK_DEATH(program_->GetUniformsiv(
        static_cast<GLsizei>(count), indices.data(), pname, params.data()));
  }
}

TEST_F(ProgramInfoManagerTest, UpdateProgramInfoIgnoresStaleLinkCount) {
  ASSERT_NE(nullptr, program_);
  EXPECT_EQ(1u, program_->link_count());

  ProgramES2Data link1_data;
  SetupProgramES2Data(&link1_data);
  link1_data.uniforms[0].type = GL_INT;
  std::vector<int8_t> link1_result(sizeof(link1_data));
  base::as_writable_byte_span(link1_result)
      .copy_from(base::byte_span_from_ref(link1_data));

  ProgramES2Data link2_data;
  SetupProgramES2Data(&link2_data);
  link2_data.uniforms[0].type = GL_FLOAT_MAT4;
  std::vector<int8_t> link2_result(sizeof(link2_data));
  base::as_writable_byte_span(link2_result)
      .copy_from(base::byte_span_from_ref(link2_data));

  UniformBlocksData stale_blocks_data;
  SetupUniformBlocksData(&stale_blocks_data);
  std::vector<int8_t> stale_blocks_result(sizeof(stale_blocks_data));
  base::as_writable_byte_span(stale_blocks_result)
      .copy_from(base::byte_span_from_ref(stale_blocks_data));

  // Relink the same program before Link 1's async return data arrives.
  program_ = nullptr;
  program_info_manager_->CreateInfo(kClientProgramId);
  {
    base::AutoLock auto_lock(program_info_manager_->lock_);
    program_ = program_info_manager_->GetProgramInfo(nullptr, kClientProgramId,
                                                     ProgramInfoManager::kNone);
    ASSERT_NE(nullptr, program_);
    EXPECT_EQ(2u, program_->link_count());
  }

  // Stale Link 1 updates must be ignored.
  program_info_manager_->UpdateProgramInfo(kClientProgramId, 1u, link1_result,
                                           ProgramInfoManager::kES2);
  program_info_manager_->UpdateProgramInfo(
      kClientProgramId, 1u, stale_blocks_result,
      ProgramInfoManager::kES3UniformBlocks);
  EXPECT_FALSE(program_->IsCached(ProgramInfoManager::kES2));
  EXPECT_FALSE(program_->IsCached(ProgramInfoManager::kES3UniformBlocks));

  // Current Link 2 update must be accepted and cached.
  program_info_manager_->UpdateProgramInfo(kClientProgramId, 2u, link2_result,
                                           ProgramInfoManager::kES2);
  EXPECT_TRUE(program_->IsCached(ProgramInfoManager::kES2));

  const Program::UniformInfo* info = program_->GetUniformInfo(0);
  ASSERT_NE(nullptr, info);
  EXPECT_EQ(static_cast<GLenum>(GL_FLOAT_MAT4), info->type);
}

TEST_F(ProgramInfoManagerTest, UpdateES2CachesInfoLog) {
  struct ProgramES2WithLog {
    ProgramInfoHeader header;
    char log[16];
  };
  constexpr std::string_view kWarning = "warn: precision";

  // Non-empty info log on successful link.
  ProgramES2WithLog data = {};
  data.header.link_status = 1;
  data.header.num_attribs = 0;
  data.header.num_uniforms = 0;
  data.header.info_log_offset = ComputeOffset(&data, data.log);
  data.header.info_log_length = static_cast<uint32_t>(kWarning.size());
  UNSAFE_TODO(memcpy(data.log, kWarning.data(), kWarning.size()));

  std::vector<int8_t> result(sizeof(data));
  base::as_writable_byte_span(result).copy_from(base::byte_span_from_ref(data));
  EXPECT_FALSE(program_->IsCached(ProgramInfoManager::kInfoLog));
  program_->UpdateES2(result);
  EXPECT_TRUE(program_->IsCached(ProgramInfoManager::kES2));
  EXPECT_TRUE(program_->IsCached(ProgramInfoManager::kInfoLog));

  GLint log_length = -1;
  EXPECT_TRUE(program_->GetProgramiv(GL_INFO_LOG_LENGTH, &log_length));
  EXPECT_EQ(static_cast<GLint>(kWarning.size() + 1), log_length);
  EXPECT_EQ(kWarning, program_->cached_info_log());

  // Empty info log on a newly linked program must return GL_INFO_LOG_LENGTH=0.
  program_ = nullptr;
  program_info_manager_->CreateInfo(kClientProgramId);
  {
    base::AutoLock auto_lock(program_info_manager_->lock_);
    program_ = program_info_manager_->GetProgramInfo(nullptr, kClientProgramId,
                                                     ProgramInfoManager::kNone);
    ASSERT_NE(nullptr, program_);
  }
  ProgramInfoHeader empty_log_header = {};
  empty_log_header.link_status = 1;
  empty_log_header.info_log_offset = sizeof(ProgramInfoHeader);
  empty_log_header.info_log_length = 0;
  std::vector<int8_t> empty_result(sizeof(empty_log_header));
  base::as_writable_byte_span(empty_result)
      .copy_from(base::byte_span_from_ref(empty_log_header));
  program_->UpdateES2(empty_result);
  EXPECT_TRUE(program_->IsCached(ProgramInfoManager::kInfoLog));
  log_length = -1;
  EXPECT_TRUE(program_->GetProgramiv(GL_INFO_LOG_LENGTH, &log_length));
  EXPECT_EQ(0, log_length);
  EXPECT_TRUE(program_->cached_info_log().empty());
}

TEST_F(ProgramInfoManagerTest, UpdateES2CachesInfoLogOnLinkFailure) {
  struct FailedLinkData {
    ProgramInfoHeader header;
    char log[32];
  };
  constexpr std::string_view kError = "Varying v_uv type mismatch";
  FailedLinkData data = {};
  data.header.link_status = 0;
  data.header.info_log_offset = ComputeOffset(&data, data.log);
  data.header.info_log_length = static_cast<uint32_t>(kError.size());
  UNSAFE_TODO(memcpy(data.log, kError.data(), kError.size()));

  std::vector<int8_t> result(sizeof(data));
  base::as_writable_byte_span(result).copy_from(base::byte_span_from_ref(data));
  program_->UpdateES2(result);

  EXPECT_FALSE(program_->IsCached(ProgramInfoManager::kES2));
  EXPECT_TRUE(program_->IsCached(ProgramInfoManager::kInfoLog));
  GLint log_length = -1;
  EXPECT_TRUE(program_->GetProgramiv(GL_INFO_LOG_LENGTH, &log_length));
  EXPECT_EQ(static_cast<GLint>(kError.size() + 1), log_length);
  EXPECT_EQ(kError, program_->cached_info_log());
}

TEST_F(ProgramInfoManagerTest, InvalidateInfoLogIgnoresStaleAsyncPush) {
  struct ProgramES2WithLog {
    ProgramInfoHeader header;
    char log[16];
  };
  constexpr std::string_view kLinkLog = "link warning";
  ProgramES2WithLog data = {};
  data.header.link_status = 1;
  data.header.info_log_offset = ComputeOffset(&data, data.log);
  data.header.info_log_length = static_cast<uint32_t>(kLinkLog.size());
  UNSAFE_TODO(memcpy(data.log, kLinkLog.data(), kLinkLog.size()));

  std::vector<int8_t> result(sizeof(data));
  base::as_writable_byte_span(result).copy_from(base::byte_span_from_ref(data));

  // Simulate glValidateProgram() arriving before async ReturnProgramInfoData.
  program_info_manager_->InvalidateCachedInfoLog(kClientProgramId);
  program_info_manager_->UpdateProgramInfo(kClientProgramId, 1u, result,
                                           ProgramInfoManager::kES2);

  // ES2 link metadata may still be cached, but the stale post-link info log
  // must NOT overwrite the invalidated post-validate state.
  EXPECT_TRUE(program_->IsCached(ProgramInfoManager::kES2));
  EXPECT_FALSE(program_->IsCached(ProgramInfoManager::kInfoLog));
}

}  // namespace gles2
}  // namespace gpu

