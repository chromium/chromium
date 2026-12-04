// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/services/isolated_xr_device/xr_sandbox_hook_linux.h"

#include <dlfcn.h>
#include <fcntl.h>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "sandbox/linux/syscall_broker/broker_file_permission.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace vr {

TEST(XrSandboxHookLinuxTest, NixOsDriverProfilePermissions) {
  base::ScopedTempDir temp;
  ASSERT_TRUE(temp.CreateUniqueTempDir());
  const auto profile = temp.GetPath().Append("run/opengl-driver");
  const auto profile_store = temp.GetPath().Append("nix/store/profile");
  const auto package = temp.GetPath().Append("nix/store/driver");
  const auto library = package.Append("lib/libGLX_nvidia.so.1");
  const auto manifest = package.Append("share/vulkan/icd.d/nvidia_icd.json");
  ASSERT_TRUE(base::CreateDirectory(library.DirName()));
  ASSERT_TRUE(base::CreateDirectory(manifest.DirName()));
  ASSERT_TRUE(base::WriteFile(library, ""));
  ASSERT_TRUE(base::WriteFile(manifest, "{}"));
  ASSERT_TRUE(base::CreateDirectory(profile.DirName()));
  ASSERT_TRUE(base::CreateDirectory(profile_store));
  ASSERT_TRUE(base::CreateSymbolicLink(profile_store, profile));
  ASSERT_TRUE(
      base::CreateSymbolicLink(package.Append("lib"), profile.Append("lib")));
  ASSERT_TRUE(base::CreateSymbolicLink(package.Append("share"),
                                       profile.Append("share")));

  const auto permissions = GetNixOsDriverFilePermissions(profile);
  auto allows_open = [&permissions](const base::FilePath& path, int flags) {
    return std::ranges::any_of(permissions, [&](const auto& permission) {
      return permission.CheckOpen(path.value().c_str(), flags).first != nullptr;
    });
  };
  EXPECT_TRUE(allows_open(profile.Append("lib/libGLX_nvidia.so.1"), O_RDONLY));
  EXPECT_TRUE(allows_open(library, O_RDONLY));
  EXPECT_TRUE(allows_open(manifest, O_RDONLY));
  EXPECT_TRUE(allows_open(profile_store, O_RDONLY));
  EXPECT_TRUE(allows_open(package, O_RDONLY));
  EXPECT_FALSE(allows_open(library, O_RDWR));
  EXPECT_FALSE(
      allows_open(temp.GetPath().Append("nix/store/other/secret"), O_RDONLY));
}

TEST(XrSandboxHookLinuxTest, MissingNixOsDriverProfile) {
  base::ScopedTempDir temp;
  ASSERT_TRUE(temp.CreateUniqueTempDir());
  EXPECT_TRUE(
      GetNixOsDriverFilePermissions(temp.GetPath().Append("missing")).empty());
}

TEST(XrSandboxHookLinuxTest, NvidiaDriverPermissions) {
  const auto permissions = GetNvidiaDriverFilePermissions();
  auto allows_open = [&permissions](const char* path, int flags) {
    return std::ranges::any_of(permissions, [&](const auto& permission) {
      return permission.CheckOpen(path, flags).first != nullptr;
    });
  };
  EXPECT_TRUE(allows_open("/sys/class/drm", O_RDONLY | O_DIRECTORY));
  EXPECT_TRUE(allows_open("/sys/module/nvidia/initstate", O_RDONLY));
  EXPECT_FALSE(allows_open("/sys/module/nvidia/initstate", O_WRONLY));
  EXPECT_TRUE(allows_open("/sys/module/nvidia_modeset/initstate", O_RDONLY));
  EXPECT_TRUE(allows_open("/dev/nvidiactl", O_RDWR));
  EXPECT_TRUE(allows_open("/dev/nvidia0", O_RDWR));
  EXPECT_TRUE(allows_open("/dev/nvidia9", O_RDWR));
  EXPECT_FALSE(allows_open("/dev/nvidia10", O_RDWR));
  EXPECT_TRUE(allows_open("/dev/nvidia-modeset", O_RDWR));
  EXPECT_TRUE(allows_open("/proc/driver/nvidia/params", O_RDONLY));
  EXPECT_FALSE(allows_open("/proc/driver/nvidia/params", O_WRONLY));

  // glvnd and EGL external-platform manifest directories (listing + files).
  EXPECT_TRUE(
      allows_open("/usr/share/glvnd/egl_vendor.d", O_RDONLY | O_DIRECTORY));
  EXPECT_TRUE(
      allows_open("/usr/share/glvnd/egl_vendor.d/10_nvidia.json", O_RDONLY));
  EXPECT_FALSE(
      allows_open("/usr/share/glvnd/egl_vendor.d/10_nvidia.json", O_WRONLY));
  EXPECT_TRUE(allows_open("/etc/glvnd/egl_vendor.d", O_RDONLY | O_DIRECTORY));
  EXPECT_TRUE(allows_open("/usr/share/egl/egl_external_platform.d",
                          O_RDONLY | O_DIRECTORY));
  EXPECT_TRUE(allows_open(
      "/usr/share/egl/egl_external_platform.d/15_nvidia_gbm.json", O_RDONLY));
  EXPECT_TRUE(
      allows_open("/etc/egl/egl_external_platform.d", O_RDONLY | O_DIRECTORY));
}

TEST(XrSandboxHookLinuxTest, NvidiaGbmAndManifestLayoutPermissions) {
  base::ScopedTempDir temp;
  ASSERT_TRUE(temp.CreateUniqueTempDir());

  // Simulate FHS distro layouts (e.g. Arch /usr/lib/gbm, Debian nvidia/current)
  // without granting recursive access over the parent library directory.
  const auto lib_dir = temp.GetPath().Append("usr/lib");
  const auto gbm_dir = lib_dir.Append("gbm");
  const auto nvidia_current = lib_dir.Append("nvidia/current");
  const auto allocator =
      nvidia_current.Append("libnvidia-allocator.so.615.78.08");
  const auto egl_lib = nvidia_current.Append("libEGL_nvidia.so.0");
  const auto egl_gbm = nvidia_current.Append("libnvidia-egl-gbm.so.1");
  const auto unrelated = lib_dir.Append("libsecret.so");
  ASSERT_TRUE(base::CreateDirectory(gbm_dir));
  ASSERT_TRUE(base::CreateDirectory(nvidia_current));
  ASSERT_TRUE(base::WriteFile(allocator, ""));
  ASSERT_TRUE(base::WriteFile(egl_lib, ""));
  ASSERT_TRUE(base::WriteFile(egl_gbm, ""));
  ASSERT_TRUE(base::WriteFile(unrelated, ""));
  const auto gbm_backend = gbm_dir.Append("nvidia-drm_gbm.so");
  ASSERT_TRUE(base::CreateSymbolicLink(allocator, gbm_backend));

  const auto egl_vendor_dir = temp.GetPath().Append("glvnd/egl_vendor.d");
  ASSERT_TRUE(base::CreateDirectory(egl_vendor_dir));
  ASSERT_TRUE(base::WriteFile(
      egl_vendor_dir.Append("10_nvidia.json"),
      std::string(R"({"file_format_version":"1.0.0","ICD":{"library_path":")") +
          egl_lib.value() + R"("}})"));
  ASSERT_TRUE(
      base::WriteFile(egl_vendor_dir.Append("15_nvidia_gbm.json"),
                      R"({"file_format_version":"1.0.0",)"
                      R"("ICD":{"library_path":"../../usr/lib/nvidia/current/)"
                      R"(libnvidia-egl-gbm.so.1"}})"));
  ASSERT_TRUE(base::WriteFile(
      egl_vendor_dir.Append("50_mesa.json"),
      std::string(R"({"file_format_version":"1.0.0","ICD":{"library_path":")") +
          unrelated.value() + R"("}})"));

  const auto permissions = GetNvidiaDriverFilePermissions(
      {egl_vendor_dir}, {gbm_dir, temp.GetPath().Append("missing/gbm")});
  auto allows_open = [&permissions](const base::FilePath& path, int flags) {
    return std::ranges::any_of(permissions, [&](const auto& permission) {
      return permission.CheckOpen(path.value().c_str(), flags).first != nullptr;
    });
  };

  EXPECT_TRUE(allows_open(gbm_dir, O_RDONLY | O_DIRECTORY));
  EXPECT_TRUE(allows_open(gbm_backend, O_RDONLY));
  EXPECT_TRUE(allows_open(allocator, O_RDONLY));
  EXPECT_FALSE(allows_open(allocator, O_RDWR));
  EXPECT_TRUE(allows_open(egl_lib, O_RDONLY));
  EXPECT_TRUE(allows_open(egl_gbm, O_RDONLY));
  // Non-NVIDIA manifest targets and unrelated libraries in /usr/lib stay
  // blocked.
  EXPECT_FALSE(allows_open(unrelated, O_RDONLY));
}

TEST(XrSandboxHookLinuxTest, ParseIcdLibraryPathAndDriverVersion) {
  EXPECT_EQ("libEGL_nvidia.so.0",
            ParseIcdLibraryPathForTesting(
                R"({"file_format_version":"1.0.0",)"
                R"("ICD":{"library_path":"libEGL_nvidia.so.0"}})"));
  EXPECT_FALSE(ParseIcdLibraryPathForTesting("not json"));
  EXPECT_FALSE(ParseIcdLibraryPathForTesting(R"({"ICD":{"library_path":""}})"));

  EXPECT_EQ("615.78.08", ExtractNvidiaDriverVersionForTesting(base::FilePath(
                             "/usr/lib/libGLX_nvidia.so.615.78.08")));
  EXPECT_EQ("550.144.03", ExtractNvidiaDriverVersionForTesting(base::FilePath(
                              "/usr/lib/x86_64-linux-gnu/nvidia/current/"
                              "libGLX_nvidia.so.550.144.03")));
  EXPECT_FALSE(ExtractNvidiaDriverVersionForTesting(
      base::FilePath("/usr/lib/libGLX_nvidia.so.0")));
  EXPECT_FALSE(ExtractNvidiaDriverVersionForTesting(
      base::FilePath("/usr/lib/libvulkan_radeon.so")));
}

TEST(XrSandboxHookLinuxTest, ParseManifest) {
  std::optional<XrRuntimeManifest> manifest = ParseXrRuntimeManifest(R"({
    "file_format_version": "1.0.0",
    "runtime": {
      "name": "Monado",
      "library_path": "/usr/lib/libopenxr_monado.so"
    }
  })");
  ASSERT_TRUE(manifest);
  EXPECT_EQ("/usr/lib/libopenxr_monado.so", manifest->library_path);
  EXPECT_EQ(XrRuntimeId::kOther, manifest->runtime_id);
}

TEST(XrSandboxHookLinuxTest, ParseSteamVrManifest) {
  std::optional<XrRuntimeManifest> manifest = ParseXrRuntimeManifest(R"({
    "file_format_version": "1.0.0",
    "runtime": {
      "VALVE_runtime_is_steamvr": true,
      "library_path": "bin/linux64/vrclient.so",
      "name": "SteamVR/OpenXR"
    }
  })");
  ASSERT_TRUE(manifest);
  EXPECT_EQ("bin/linux64/vrclient.so", manifest->library_path);
  EXPECT_EQ(XrRuntimeId::kSteamVr, manifest->runtime_id);
}

TEST(XrSandboxHookLinuxTest, SteamVrMarkerMustBeTrue) {
  std::optional<XrRuntimeManifest> manifest = ParseXrRuntimeManifest(R"({
    "runtime": {
      "VALVE_runtime_is_steamvr": false,
      "library_path": "libfoo.so"
    }
  })");
  ASSERT_TRUE(manifest);
  EXPECT_EQ(XrRuntimeId::kOther, manifest->runtime_id);

  manifest = ParseXrRuntimeManifest(R"({
    "runtime": {
      "VALVE_runtime_is_steamvr": "true",
      "library_path": "libfoo.so"
    }
  })");
  ASSERT_TRUE(manifest);
  EXPECT_EQ(XrRuntimeId::kOther, manifest->runtime_id);
}

class XrSandboxHookLinuxLoaderTest : public testing::Test {
 protected:
  // libc stands in for a runtime the hook already loaded by its real path.
  static base::FilePath LibcPath() {
    // Look up the symbol via dlsym() rather than taking &gnu_get_libc_version:
    // under CFI-icall, a function pointer can resolve to a local jump table
    // entry in this binary instead of libc.so.
    void* sym = dlsym(RTLD_DEFAULT, "gnu_get_libc_version");
    Dl_info info;
    if (!sym || !dladdr(sym, &info)) {
      return base::FilePath();
    }
    return base::MakeAbsoluteFilePath(base::FilePath(info.dli_fname));
  }

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    manifest_ = temp_dir_.GetPath().Append("share/openxr/1/manifest.json");
    ASSERT_TRUE(base::CreateDirectory(manifest_.DirName()));
    ASSERT_TRUE(base::WriteFile(manifest_, "{}"));
    libc_ = LibcPath();
    ASSERT_FALSE(libc_.empty());
  }

  base::ScopedTempDir temp_dir_;
  base::FilePath manifest_;
  base::FilePath libc_;
};

TEST_F(XrSandboxHookLinuxLoaderTest, AliasReachesLoadedLibrary) {
  base::FilePath lib = temp_dir_.GetPath().Append("lib");
  ASSERT_TRUE(base::CreateSymbolicLink(libc_.DirName(), lib));
  std::string library_path = "../../../lib/" + libc_.BaseName().value();
  EXPECT_TRUE(AliasRuntimeLibraryForLoader(manifest_.value(), library_path));

  // Once the path cannot be opened, as in the sandbox, the loader's dlopen()
  // still finds the library by name.
  ASSERT_TRUE(base::DeleteFile(lib));
  std::string name = base::MakeAbsoluteFilePath(manifest_).DirName().value() +
                     "/" + library_path;
  void* handle = dlopen(name.c_str(), RTLD_NOW);
  EXPECT_TRUE(handle);
  EXPECT_EQ(handle, dlopen(libc_.value().c_str(), RTLD_NOW | RTLD_NOLOAD));
}

TEST_F(XrSandboxHookLinuxLoaderTest, AliasNeverLoadsAnotherFile) {
  base::FilePath copy = temp_dir_.GetPath().Append("lib/libcopy.so");
  ASSERT_TRUE(base::CreateDirectory(copy.DirName()));
  ASSERT_TRUE(base::CopyFile(libc_, copy));
  EXPECT_FALSE(AliasRuntimeLibraryForLoader(manifest_.value(),
                                            "../../../lib/libcopy.so"));
  EXPECT_FALSE(dlopen(copy.value().c_str(), RTLD_NOW | RTLD_NOLOAD));
}

TEST_F(XrSandboxHookLinuxLoaderTest, AliasSkipsAbsoluteAndBareNames) {
  EXPECT_FALSE(AliasRuntimeLibraryForLoader(manifest_.value(), libc_.value()));
  EXPECT_FALSE(AliasRuntimeLibraryForLoader(manifest_.value(),
                                            libc_.BaseName().value()));
}

TEST(XrSandboxHookLinuxTest, RejectsManifestWithoutLibrary) {
  EXPECT_FALSE(ParseXrRuntimeManifest("not json"));
  EXPECT_FALSE(ParseXrRuntimeManifest(R"({"file_format_version": "1.0.0"})"));
  EXPECT_FALSE(ParseXrRuntimeManifest(R"({"runtime": {"name": "x"}})"));
  EXPECT_FALSE(ParseXrRuntimeManifest(R"({"runtime": {"library_path": ""}})"));
}

}  // namespace vr
