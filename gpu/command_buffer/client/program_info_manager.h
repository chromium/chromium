// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GPU_COMMAND_BUFFER_CLIENT_PROGRAM_INFO_MANAGER_H_
#define GPU_COMMAND_BUFFER_CLIENT_PROGRAM_INFO_MANAGER_H_

#include <GLES3/gl3.h>
#include <stdint.h>

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "base/feature_list.h"
#include "base/gtest_prod_util.h"
#include "base/synchronization/lock.h"
#include "gles2_impl_export.h"
#include "gpu/command_buffer/client/gles2_implementation.h"

namespace gpu {
namespace gles2 {

// Kill switch for caching attached shader info logs and shader
// GL_INFO_LOG_LENGTH in ProgramInfoManager.
GLES2_IMPL_EXPORT BASE_DECLARE_FEATURE(kCacheShaderInfoLog);

// Manages info about OpenGL ES Programs.
class GLES2_IMPL_EXPORT ProgramInfoManager {
 public:
  ProgramInfoManager();
  ~ProgramInfoManager();

  void CreateInfo(GLuint program);

  void DeleteInfo(GLuint program);

  // Clears cached info log on glValidateProgram (glLinkProgram uses CreateInfo).
  void InvalidateCachedInfoLog(GLuint program);

  // Clears cached shader info log on glCompileShader or glDeleteShader.
  void InvalidateCachedShaderInfoLog(GLuint shader);

  bool GetProgramiv(
      GLES2Implementation* gl, GLuint program, GLenum pname, GLint* params);

  // Returns the cached program info log, fetching via GetProgramInfoCHROMIUM
  // (or GetProgramInfoLogHelper after glValidateProgram) on a cache miss for
  // linked programs.
  bool GetCachedProgramInfoLog(GLES2Implementation* gl,
                               GLuint program,
                               GLsizei bufsize,
                               GLsizei* length,
                               char* infolog);

  // Pure opportunistic cache lookups for attached shader info logs populated
  // via GetProgramInfoCHROMIUM. On a miss, returns false so GLES2Implementation
  // falls back directly to GPU IPC (preserving exact GL error semantics for
  // unlinked, unattached, or invalid shader IDs).
  bool GetCachedShaderiv(GLuint shader, GLenum pname, GLint* params);

  bool GetCachedShaderInfoLog(GLuint shader,
                              GLsizei bufsize,
                              GLsizei* length,
                              char* infolog);

  GLint GetAttribLocation(
      GLES2Implementation* gl, GLuint program, const char* name);

  GLint GetUniformLocation(
      GLES2Implementation* gl, GLuint program, const char* name);

  GLint GetFragDataIndex(GLES2Implementation* gl,
                         GLuint program,
                         const char* name);

  GLint GetFragDataLocation(
      GLES2Implementation* gl, GLuint program, const char* name);

  bool GetActiveAttrib(
      GLES2Implementation* gl, GLuint program, GLuint index, GLsizei bufsize,
      GLsizei* length, GLint* size, GLenum* type, char* name);

  bool GetActiveUniform(
      GLES2Implementation* gl, GLuint program, GLuint index, GLsizei bufsize,
      GLsizei* length, GLint* size, GLenum* type, char* name);

  GLuint GetUniformBlockIndex(
      GLES2Implementation* gl, GLuint program, const char* name);

  bool GetActiveUniformBlockName(
      GLES2Implementation* gl, GLuint program, GLuint index,
      GLsizei buf_size, GLsizei* length, char* name);

  bool GetActiveUniformBlockiv(
      GLES2Implementation* gl, GLuint program, GLuint index,
      GLenum pname, GLint* params);

  // Attempt to update the |index| uniform block binding.
  // It's no op if the program does not exist, or the |index| uniform block
  // is not in the cache, or binding >= GL_MAX_UNIFORM_BUFFER_BINDINGS.
  void UniformBlockBinding(
      GLES2Implementation* gl, GLuint program, GLuint index, GLuint binding);

  bool GetTransformFeedbackVarying(
      GLES2Implementation* gl, GLuint program, GLuint index, GLsizei bufsize,
      GLsizei* length, GLsizei* size, GLenum* type, char* name);

  bool GetUniformIndices(
      GLES2Implementation* gl, GLuint program, GLsizei count,
      const char* const* names, GLuint* indices);

  bool GetActiveUniformsiv(
      GLES2Implementation* gl, GLuint program, GLsizei count,
      const GLuint* indices, GLenum pname, GLint* params);

  bool GetProgramInterfaceiv(
      GLES2Implementation* gl, GLuint program, GLenum program_interface,
      GLenum pname, GLint* params);

  enum ProgramInfoType {
    kES2,
    kES3UniformBlocks,
    kES3TransformFeedbackVaryings,
    kES3Uniformsiv,
    kInfoLog,
    kNone,
  };

  void UpdateProgramInfo(GLuint program,
                         uint32_t link_count,
                         base::span<const int8_t> result,
                         ProgramInfoType type);

 private:
  friend class ProgramInfoManagerTest;

  FRIEND_TEST_ALL_PREFIXES(ProgramInfoManagerTest, UpdateES2);
  FRIEND_TEST_ALL_PREFIXES(ProgramInfoManagerTest, UpdateES2CachesInfoLog);
  FRIEND_TEST_ALL_PREFIXES(ProgramInfoManagerTest,
                           UpdateES2CachesInfoLogOnLinkFailure);
  FRIEND_TEST_ALL_PREFIXES(ProgramInfoManagerTest,
                           InvalidateInfoLogIgnoresStaleAsyncPush);
  FRIEND_TEST_ALL_PREFIXES(ProgramInfoManagerTest, UpdateES3UniformBlocks);
  FRIEND_TEST_ALL_PREFIXES(ProgramInfoManagerTest,
                           UpdateES3TransformFeedbackVaryings);
  FRIEND_TEST_ALL_PREFIXES(ProgramInfoManagerTest,
                           GetActiveUniformsivCached);
  FRIEND_TEST_ALL_PREFIXES(ProgramInfoManagerTest,
                           GetUniformsivChecksES2MatchesES3Count);
  FRIEND_TEST_ALL_PREFIXES(ProgramInfoManagerTest,
                           UpdateProgramInfoIgnoresStaleLinkCount);

  // Need GLES2_IMPL_EXPORT for tests.
  class GLES2_IMPL_EXPORT Program {
   public:
    struct UniformInfo {
      UniformInfo(GLsizei _size, GLenum _type, const std::string& _name);
      UniformInfo(const UniformInfo& other);
      ~UniformInfo();

      GLsizei size;
      GLenum type;
      bool is_array;
      std::string name;
      std::vector<GLint> element_locations;
    };
    struct UniformES3 {
      UniformES3();
      ~UniformES3();

      GLint block_index;
      GLint offset;
      GLint array_stride;
      GLint matrix_stride;
      GLint is_row_major;
    };
    struct VertexAttrib {
      VertexAttrib(GLsizei _size, GLenum _type, const std::string& _name,
                   GLint _location);
      ~VertexAttrib();

      GLsizei size;
      GLenum type;
      GLint location;
      std::string name;
    };
    struct UniformBlock {
      UniformBlock();
      UniformBlock(const UniformBlock& other);
      ~UniformBlock();

      GLuint binding;
      GLuint data_size;
      std::vector<GLuint> active_uniform_indices;
      GLboolean referenced_by_vertex_shader;
      GLboolean referenced_by_fragment_shader;
      std::string name;
    };
    struct TransformFeedbackVarying {
      TransformFeedbackVarying();
      ~TransformFeedbackVarying();

      GLsizei size;
      GLenum type;
      std::string name;
    };

    explicit Program(uint32_t link_count = 0, uint64_t link_shader_epoch = 0);
    Program(const Program& other);
    ~Program();

    const VertexAttrib* GetAttribInfo(GLint index) const;

    GLint GetAttribLocation(const std::string& name) const;

    const UniformInfo* GetUniformInfo(GLint index) const;

    // Gets the location of a uniform by name.
    GLint GetUniformLocation(const std::string& name) const;
    // Gets the index of a uniform by name. Return INVALID_INDEX in failure.
    GLuint GetUniformIndex(const std::string& name) const;

    bool GetUniformsiv(
        GLsizei count, const GLuint* indices, GLenum pname, GLint* params);

    GLint GetFragDataIndex(const std::string& name) const;
    void CacheFragDataIndex(const std::string& name, GLint index);

    GLint GetFragDataLocation(const std::string& name) const;
    void CacheFragDataLocation(const std::string& name, GLint loc);

    bool GetProgramiv(GLenum pname, GLint* params);

    // Gets the index of a uniform block by name.
    GLuint GetUniformBlockIndex(const std::string& name) const;
    const UniformBlock* GetUniformBlock(GLuint index) const;
    // Update the binding if the |index| uniform block is in the cache.
    void UniformBlockBinding(GLuint index, GLuint binding);

    const TransformFeedbackVarying* GetTransformFeedbackVarying(
        GLuint index) const;

    // Updates the ES2 only program info after a successful link.
    void UpdateES2(base::span<const int8_t> result);

    // Updates the ES3 UniformBlock info after a successful link.
    void UpdateES3UniformBlocks(base::span<const int8_t> result);

    // Updates the ES3 Uniformsiv info after a successful link.
    void UpdateES3Uniformsiv(base::span<const int8_t> result);

    // Updates the ES3 TransformFeedbackVaryings info after a successful link.
    void UpdateES3TransformFeedbackVaryings(base::span<const int8_t> result);

    void UpdateCachedInfoLog(std::string_view info_log);
    void InvalidateCachedInfoLog();
    const std::string& cached_info_log() const { return info_log_; }

    bool IsCached(ProgramInfoType type) const;

    uint32_t link_count() const { return link_count_; }
    uint32_t validate_count() const { return validate_count_; }
    uint64_t link_shader_epoch() const { return link_shader_epoch_; }

   private:
    bool cached_es2_;
    bool cached_info_log_ = false;
    std::string info_log_;

    GLsizei max_attrib_name_length_;

    // Attrib by index.
    std::vector<VertexAttrib> attrib_infos_;

    GLsizei max_uniform_name_length_;

    // Uniform info by index.
    std::vector<UniformInfo> uniform_infos_;

    // This is true if glLinkProgram was successful last time it was called.
    bool link_status_;

    // BELOW ARE ES3 ONLY INFORMATION.

    bool cached_es3_uniform_blocks_;

    uint32_t active_uniform_block_max_name_length_;

    // Uniform blocks by index.
    std::vector<UniformBlock> uniform_blocks_;

    bool cached_es3_transform_feedback_varyings_;

    uint32_t transform_feedback_varying_max_length_;
    GLenum transform_feedback_buffer_mode_;

    // TransformFeedback varyings by index.
    std::vector<TransformFeedbackVarying> transform_feedback_varyings_;

    bool cached_es3_uniformsiv_;

    std::vector<UniformES3> uniforms_es3_;

    std::unordered_map<std::string, GLint> frag_data_locations_;
    std::unordered_map<std::string, GLint> frag_data_indices_;

    uint32_t link_count_ = 0;
    uint32_t validate_count_ = 0;
    uint64_t link_shader_epoch_ = 0;
  };

  static constexpr size_t kMaxTrackedShaderInvalidationEpochs = 1024;
  static constexpr size_t kMaxCachedShaderInfoLogEntries = 4096;
  static constexpr size_t kMaxTotalCachedShaderInfoLogBytes = 1024 * 1024;

  void UpdateCachedShaderInfoLogs(base::span<const int8_t> result,
                                  uint64_t link_shader_epoch)
      EXCLUSIVE_LOCKS_REQUIRED(lock_);

  Program* GetProgramInfo(GLES2Implementation* gl,
                          GLuint program,
                          ProgramInfoType type) EXCLUSIVE_LOCKS_REQUIRED(lock_);

  typedef std::unordered_map<GLuint, Program> ProgramInfoMap;

  ProgramInfoMap program_infos_ GUARDED_BY(lock_);
  std::unordered_map<GLuint, std::string> shader_info_logs_ GUARDED_BY(lock_);
  size_t cached_shader_info_log_bytes_ GUARDED_BY(lock_) = 0;
  std::unordered_map<GLuint, uint64_t> shader_invalidation_epochs_
      GUARDED_BY(lock_);
  uint64_t shader_epoch_ GUARDED_BY(lock_) = 0;
  uint64_t shader_epoch_floor_ GUARDED_BY(lock_) = 0;

  mutable base::Lock lock_;
};

}  // namespace gles2
}  // namespace gpu

#endif  // GPU_COMMAND_BUFFER_CLIENT_PROGRAM_INFO_MANAGER_H_
