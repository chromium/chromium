// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_WEBNN_WEBNN_DAWN_WIRE_TEST_HELPER_H_
#define SERVICES_WEBNN_WEBNN_DAWN_WIRE_TEST_HELPER_H_

#include <memory>

#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "services/webnn/public/cpp/webgpu_context_properties.h"

struct DawnProcTable;
struct WGPUInstanceImpl;

namespace base {
class SingleThreadTaskRunner;
}  // namespace base

namespace webnn::test {

// Interface for a checked-out native Dawn instance injected from the native
// test support TU, avoiding both exposing `DawnNative.h` to the wire-client TU
// and creating a circular dependency back to `webnn_test_environment`.
class TestDawnNativeInstance {
 public:
  TestDawnNativeInstance() = default;
  TestDawnNativeInstance(const TestDawnNativeInstance&) = delete;
  TestDawnNativeInstance& operator=(const TestDawnNativeInstance&) = delete;
  virtual ~TestDawnNativeInstance() = default;

  virtual WGPUInstanceImpl* Get() = 0;
  virtual const DawnProcTable& GetProcs() const = 0;
  virtual bool ProcessEvents() = 0;
};

using AcquireTestDawnNativeInstanceCallback =
    base::OnceCallback<std::unique_ptr<TestDawnNativeInstance>()>;

// Creates a WebGPU context backed by an in-process Dawn wire client/server pair
// using a native Dawn instance obtained from `acquire_native_instance`, and
// invokes `callback` with the resulting `WebGpuContextProperties`.
void CreateTestDawnWireWebGpuContext(
    AcquireTestDawnNativeInstanceCallback acquire_native_instance,
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    WebGpuContextHelperOnceCallback callback);

}  // namespace webnn::test

#endif  // SERVICES_WEBNN_WEBNN_DAWN_WIRE_TEST_HELPER_H_
