// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gl/android/egl_fence_utils.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <cstdint>
#include <memory>
#include <utility>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/scoped_file.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gl/egl_mock.h"
#include "ui/gl/gl_context_stub.h"
#include "ui/gl/gl_display.h"
#include "ui/gl/gl_egl_api_implementation.h"
#include "ui/gl/gl_features.h"
#include "ui/gl/gl_implementation.h"
#include "ui/gl/gl_mock.h"
#include "ui/gl/gl_surface_stub.h"
#include "ui/gl/test/gl_surface_test_support.h"

namespace gl {
namespace {

using ::testing::_;
using ::testing::ElementsAre;
using ::testing::NiceMock;
using ::testing::Return;

constexpr const char* kNativeFenceAndWaitSyncExts =
    "EGL_ANDROID_native_fence_sync EGL_KHR_wait_sync";

EGLDisplay DummyDisplay() {
  return reinterpret_cast<EGLDisplay>(0x1001);
}

EGLSyncKHR DummySync() {
  return reinterpret_cast<EGLSyncKHR>(0x2001);
}

base::ScopedFD CreateTestEventFd(uint64_t initial_value) {
  return base::ScopedFD(eventfd(initial_value, EFD_NONBLOCK | EFD_CLOEXEC));
}

bool IsFdClosed(int fd) {
  return fcntl(fd, F_GETFD) == -1 && errno == EBADF;
}

class EglFenceUtilsTest : public testing::Test {
 public:
  void SetUp() override {
    SetGLGetProcAddressProc(MockGLInterface::GetGLProcAddress);
    display_ = GLSurfaceTestSupport::InitializeOneOffWithMockBindings()
                   ->GetAs<GLDisplayEGL>();
    gl_ = std::make_unique<NiceMock<MockGLInterface>>();
    MockGLInterface::SetGLInterface(gl_.get());

    context_ = base::MakeRefCounted<GLContextStub>();
    surface_ = base::MakeRefCounted<GLSurfaceStub>();
    context_->MakeCurrent(surface_.get());

    SetGLGetProcAddressProc(MockEGLInterface::GetGLProcAddress);
    egl_ = std::make_unique<NiceMock<MockEGLInterface>>();
    MockEGLInterface::SetEGLInterface(egl_.get());
    ON_CALL(*egl_, QueryString(_, EGL_EXTENSIONS))
        .WillByDefault(Return(kNativeFenceAndWaitSyncExts));
    ON_CALL(*egl_, GetCurrentDisplay()).WillByDefault(Return(DummyDisplay()));
    ON_CALL(*egl_, Terminate(_)).WillByDefault(Return(true));

    ClearBindingsEGL();
    InitializeStaticGLBindingsEGL();
    display_->InitializeForTesting();
  }

  void TearDown() override {
    context_ = nullptr;
    surface_ = nullptr;
    MockGLInterface::SetGLInterface(nullptr);
    gl_.reset();
    GLSurfaceTestSupport::ShutdownGL(display_);
    display_ = nullptr;
    MockEGLInterface::SetEGLInterface(nullptr);
    egl_.reset();
  }

 protected:
  void ExpectCreateSyncAndCloseFd(int raw_fd) {
    EXPECT_CALL(*egl_, CreateSyncKHR(_, EGL_SYNC_NATIVE_FENCE_ANDROID, _))
        .WillOnce([raw_fd](EGLDisplay, EGLenum, const EGLint* attribs) {
          EXPECT_NE(attribs, nullptr);
          if (attribs) {
            // SAFETY: MockEGLInterface::CreateSyncKHR mirrors the C API and
            // takes a raw EGL_NONE-terminated pointer with no length;
            // InsertEglFenceAndWait always passes a 3-element array.
            EXPECT_THAT(UNSAFE_BUFFERS(base::span(attribs, 3u)),
                        ElementsAre(EGL_SYNC_NATIVE_FENCE_FD_ANDROID, raw_fd,
                                    EGL_NONE));
          }
          close(raw_fd);
          return DummySync();
        });
  }

  std::unique_ptr<NiceMock<MockGLInterface>> gl_;
  std::unique_ptr<NiceMock<MockEGLInterface>> egl_;
  scoped_refptr<GLContextStub> context_;
  scoped_refptr<GLSurfaceStub> surface_;
  raw_ptr<GLDisplayEGL> display_ = nullptr;
};

TEST_F(EglFenceUtilsTest, InvalidFdReturnsTrueWithoutEglCalls) {
  base::test::ScopedFeatureList feature_list(
      features::kOptimizeInsertEglFenceAndWait);
  EXPECT_CALL(*egl_, CreateSyncKHR(_, _, _)).Times(0);
  EXPECT_CALL(*gl_, Flush()).Times(0);

  const bool ok = InsertEglFenceAndWait(base::ScopedFD());

  EXPECT_TRUE(ok);
}

TEST_F(EglFenceUtilsTest, SignaledFdSkipsEglAndFlush) {
  base::test::ScopedFeatureList feature_list(
      features::kOptimizeInsertEglFenceAndWait);
  base::ScopedFD fd = CreateTestEventFd(1);
  ASSERT_TRUE(fd.is_valid());
  const int raw_fd = fd.get();
  EXPECT_CALL(*egl_, CreateSyncKHR(_, _, _)).Times(0);
  EXPECT_CALL(*gl_, Flush()).Times(0);

  const bool ok = InsertEglFenceAndWait(std::move(fd));

  EXPECT_TRUE(ok);
  EXPECT_TRUE(IsFdClosed(raw_fd));
}

TEST_F(EglFenceUtilsTest, UnsignaledFdWaitsWithoutFlushWhenEnabled) {
  base::test::ScopedFeatureList feature_list(
      features::kOptimizeInsertEglFenceAndWait);
  base::ScopedFD fd = CreateTestEventFd(0);
  ASSERT_TRUE(fd.is_valid());
  const int raw_fd = fd.get();
  ExpectCreateSyncAndCloseFd(raw_fd);
  EXPECT_CALL(*egl_, WaitSyncKHR(_, DummySync(), 0)).WillOnce(Return(EGL_TRUE));
  EXPECT_CALL(*egl_, DestroySyncKHR(_, DummySync())).WillOnce(Return(EGL_TRUE));
  EXPECT_CALL(*gl_, Flush()).Times(0);

  const bool ok = InsertEglFenceAndWait(std::move(fd));

  EXPECT_TRUE(ok);
  EXPECT_TRUE(IsFdClosed(raw_fd));
}

TEST_F(EglFenceUtilsTest, SignaledFdImportsAndFlushesWhenDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kOptimizeInsertEglFenceAndWait);
  // A signaled FD verifies both the poll() early-out and flush-skip gates.
  base::ScopedFD fd = CreateTestEventFd(1);
  ASSERT_TRUE(fd.is_valid());
  const int raw_fd = fd.get();
  ExpectCreateSyncAndCloseFd(raw_fd);
  EXPECT_CALL(*gl_, Flush()).Times(1);
  EXPECT_CALL(*egl_, WaitSyncKHR(_, DummySync(), 0)).WillOnce(Return(EGL_TRUE));
  EXPECT_CALL(*egl_, DestroySyncKHR(_, DummySync())).WillOnce(Return(EGL_TRUE));

  const bool ok = InsertEglFenceAndWait(std::move(fd));

  EXPECT_TRUE(ok);
  EXPECT_TRUE(IsFdClosed(raw_fd));
}

TEST_F(EglFenceUtilsTest, UnsignaledFdFallsBackToClientWaitWithoutWaitSyncExt) {
  base::test::ScopedFeatureList feature_list(
      features::kOptimizeInsertEglFenceAndWait);
  display_->ext->b_EGL_KHR_wait_sync = false;
  base::ScopedFD fd = CreateTestEventFd(0);
  ASSERT_TRUE(fd.is_valid());
  const int raw_fd = fd.get();
  ExpectCreateSyncAndCloseFd(raw_fd);
  EXPECT_CALL(*egl_, WaitSyncKHR(_, _, _)).Times(0);
  EXPECT_CALL(*egl_, ClientWaitSyncKHR(_, DummySync(), 0, EGL_FOREVER_KHR))
      .WillOnce(Return(EGL_CONDITION_SATISFIED_KHR));
  EXPECT_CALL(*egl_, DestroySyncKHR(_, DummySync())).WillOnce(Return(EGL_TRUE));
  EXPECT_CALL(*gl_, Flush()).Times(0);

  const bool ok = InsertEglFenceAndWait(std::move(fd));

  EXPECT_TRUE(ok);
  EXPECT_TRUE(IsFdClosed(raw_fd));
}

TEST_F(EglFenceUtilsTest, UnsignaledFdNoDisplayReturnsFalseAndClosesFd) {
  base::test::ScopedFeatureList feature_list(
      features::kOptimizeInsertEglFenceAndWait);
  base::ScopedFD fd = CreateTestEventFd(0);
  ASSERT_TRUE(fd.is_valid());
  const int raw_fd = fd.get();
  ON_CALL(*egl_, GetCurrentDisplay()).WillByDefault(Return(EGL_NO_DISPLAY));
  EXPECT_CALL(*egl_, CreateSyncKHR(_, _, _)).Times(0);
  EXPECT_CALL(*gl_, Flush()).Times(0);

  const bool ok = InsertEglFenceAndWait(std::move(fd));

  EXPECT_FALSE(ok);
  EXPECT_TRUE(IsFdClosed(raw_fd));
}

TEST_F(EglFenceUtilsTest, CreateSyncFailureReturnsFalseAndClosesFd) {
  base::test::ScopedFeatureList feature_list(
      features::kOptimizeInsertEglFenceAndWait);
  base::ScopedFD fd = CreateTestEventFd(0);
  ASSERT_TRUE(fd.is_valid());
  const int raw_fd = fd.get();
  EXPECT_CALL(*egl_, CreateSyncKHR(_, EGL_SYNC_NATIVE_FENCE_ANDROID, _))
      .WillOnce(Return(EGL_NO_SYNC_KHR));
  EXPECT_CALL(*egl_, WaitSyncKHR(_, _, _)).Times(0);
  EXPECT_CALL(*egl_, DestroySyncKHR(_, _)).Times(0);
  EXPECT_CALL(*gl_, Flush()).Times(0);

  const bool ok = InsertEglFenceAndWait(std::move(fd));

  EXPECT_FALSE(ok);
  EXPECT_TRUE(IsFdClosed(raw_fd));
}

}  // namespace
}  // namespace gl
