// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_WEBNN_ORT_PLATFORM_FUNCTIONS_ORT_H_
#define SERVICES_WEBNN_ORT_PLATFORM_FUNCTIONS_ORT_H_

#include <windows.h>

#include <atomic>
#include <string_view>

#include "base/component_export.h"
#include "base/files/file_path.h"
#include "base/scoped_native_library.h"
#include "base/strings/cstring_view.h"
#include "services/webnn/public/cpp/package_version.h"
#include "third_party/windows_app_sdk_headers/src/inc/abi/winml/winml/onnxruntime_c_api.h"

namespace webnn::ort {

class COMPONENT_EXPORT(WEBNN_SERVICE) PlatformFunctions {
 public:
  PlatformFunctions(const PlatformFunctions&) = delete;
  PlatformFunctions& operator=(const PlatformFunctions&) = delete;
  ~PlatformFunctions();

  // Ensures PlatformFunctions has been initialized. Returns true if an instance
  // is available.
  static bool EnsureInitialized();

  // Returns the initialized instance. CHECKs that the instance has been
  // initialized via EnsureInitialized().
  static PlatformFunctions* GetInstance();

  // Returns the instance, or nullptr if it has not been initialized. Never
  // triggers initialization and can be called on any sequence.
  static PlatformFunctions* TryGetInstance();

  const OrtApi* ort_api() const { return ort_api_.get(); }
  const OrtModelEditorApi* ort_model_editor_api() const {
    return ort_model_editor_api_.get();
  }
  const OrtCompileApi* ort_compile_api() const {
    return ort_compile_api_.get();
  }
  const OrtInteropApi* ort_interop_api() const {
    return ort_interop_api_.get();
  }

  // Path and version of the loaded onnxruntime.dll.
  const base::FilePath& library_path() const { return library_path_; }
  std::string_view GetLibraryVersion() const;

  static base::FilePath InitializePackageDependency(
      base::wcstring_view package_family_name,
      PackageVersion min_version);

 private:
  PlatformFunctions(base::ScopedNativeLibrary ort_library,
                    base::FilePath library_path,
                    const OrtApi* ort_api,
                    const OrtModelEditorApi* ort_model_editor_api,
                    const OrtCompileApi* ort_compile_api,
                    const OrtInteropApi* ort_interop_api);

  // Tries to load onnxruntime.dll from the WinML package. Returns false if
  // the Windows version is too old or the WinML package cannot be loaded.
  static bool InitializeWinML();

  // Loads onnxruntime.dll from the given path, resolves APIs, and sets the
  // global instance. Returns true on success.
  static bool InitializeFromPath(const base::FilePath& ort_library_path);

  // Atomic because it is written on the sequence that loads the library and
  // may be read on others through TryGetInstance().
  static std::atomic<PlatformFunctions*> g_instance_;

  base::ScopedNativeLibrary ort_library_;
  const base::FilePath library_path_;
  raw_ptr<const OrtApi> ort_api_ = nullptr;
  raw_ptr<const OrtModelEditorApi> ort_model_editor_api_ = nullptr;
  raw_ptr<const OrtCompileApi> ort_compile_api_ = nullptr;
  raw_ptr<const OrtInteropApi> ort_interop_api_ = nullptr;
};

}  // namespace webnn::ort

#endif  // SERVICES_WEBNN_ORT_PLATFORM_FUNCTIONS_ORT_H_
