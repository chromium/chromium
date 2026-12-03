// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/file_system_access/file_system_sync_access_handle.h"

#include <array>
#include <utility>

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_access_handle_host.mojom-blink.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_file_delegate_host.mojom-blink.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_file_handle.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_file_system_read_write_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_file_system_sync_access_handle_mode.h"
#include "third_party/blink/renderer/modules/file_system_access/file_system_access_file_delegate.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"

namespace blink {

class FileSystemSyncAccessHandleTest : public testing::Test {
 protected:
  FileSystemSyncAccessHandle* CreateHandle(
      ExecutionContext* context,
      FileSystemAccessFileDelegate* file_delegate) {
    mojo::PendingRemote<mojom::blink::FileSystemAccessAccessHandleHost>
        access_handle_host_remote;
    access_handle_host_receiver_ =
        access_handle_host_remote.InitWithNewPipeAndPassReceiver();
    return MakeGarbageCollected<FileSystemSyncAccessHandle>(
        context, file_delegate, std::move(access_handle_host_remote),
        V8FileSystemSyncAccessHandleMode(
            V8FileSystemSyncAccessHandleMode::Enum::kReadwrite));
  }

  // Sets up the Blink scheduler and task runners used by the handle.
  test::TaskEnvironment task_environment_;

  // Keeps the access handle host pipe connected while the test runs.
  mojo::PendingReceiver<mojom::blink::FileSystemAccessAccessHandleHost>
      access_handle_host_receiver_;
};

// Destroying the execution context resets the Mojo remotes of the handle and
// of the incognito file delegate. Every method must then throw instead of
// using the reset remotes.
TEST_F(FileSystemSyncAccessHandleTest,
       IncognitoMethodsThrowAfterContextDestroyed) {
  V8TestingScope scope;
  mojo::PendingRemote<mojom::blink::FileSystemAccessFileDelegateHost>
      file_delegate_host_remote;
  auto file_delegate_host_receiver =
      file_delegate_host_remote.InitWithNewPipeAndPassReceiver();
  FileSystemSyncAccessHandle* handle = CreateHandle(
      scope.GetExecutionContext(),
      FileSystemAccessFileDelegate::CreateForIncognito(
          scope.GetExecutionContext(), std::move(file_delegate_host_remote)));

  scope.GetExecutionContext()->NotifyContextDestroyed();

  {
    DummyExceptionStateForTesting exception_state;
    handle->flush(exception_state);
    EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
              exception_state.CodeAs<DOMExceptionCode>());
  }
  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_EQ(0u, handle->getSize(exception_state));
    EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
              exception_state.CodeAs<DOMExceptionCode>());
  }
  {
    DummyExceptionStateForTesting exception_state;
    handle->truncate(0, exception_state);
    EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
              exception_state.CodeAs<DOMExceptionCode>());
  }
  {
    DummyExceptionStateForTesting exception_state;
    const std::array<uint8_t, 1> data = {0};
    EXPECT_EQ(0u, handle->write(data, FileSystemReadWriteOptions::Create(),
                                exception_state));
    EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
              exception_state.CodeAs<DOMExceptionCode>());
  }

  // close() stays a no-op.
  handle->close();
}

// Regression test for crbug.com/582394606: a write after the execution context
// was destroyed used to reach the reset FileSystemAccessFileModificationHost
// remote and crash.
TEST_F(FileSystemSyncAccessHandleTest, WriteThrowsAfterContextDestroyed) {
  V8TestingScope scope;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::File backing_file(
      temp_dir.GetPath().AppendASCII("file"),
      base::File::FLAG_CREATE | base::File::FLAG_READ | base::File::FLAG_WRITE);
  ASSERT_TRUE(backing_file.IsValid());

  mojo::PendingRemote<mojom::blink::FileSystemAccessFileModificationHost>
      modification_host_remote;
  auto modification_host_receiver =
      modification_host_remote.InitWithNewPipeAndPassReceiver();

  // Seed one allocation block so the write does not issue a synchronous
  // capacity request, which nothing in this test would answer.
  auto regular_file = mojom::blink::FileSystemAccessRegularFile::New(
      std::move(backing_file), 1024 * 1024,
      std::move(modification_host_remote));
  FileSystemAccessFileDelegate* file_delegate =
      FileSystemAccessFileDelegate::Create(scope.GetExecutionContext(),
                                           std::move(regular_file));
  FileSystemSyncAccessHandle* handle =
      CreateHandle(scope.GetExecutionContext(), file_delegate);

  const std::array<uint8_t, 1> data = {0};
  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_EQ(1u, handle->write(data, FileSystemReadWriteOptions::Create(),
                                exception_state));
    EXPECT_FALSE(exception_state.HadException());
  }

  scope.GetExecutionContext()->NotifyContextDestroyed();

  {
    DummyExceptionStateForTesting exception_state;
    EXPECT_EQ(0u, handle->write(data, FileSystemReadWriteOptions::Create(),
                                exception_state));
    EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
              exception_state.CodeAs<DOMExceptionCode>());
  }

  // Close the file so that `temp_dir` can be deleted on every platform.
  file_delegate->Close();
}

}  // namespace blink
