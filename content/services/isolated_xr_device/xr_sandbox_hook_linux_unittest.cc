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

TEST(XrSandboxHookLinuxTest, SteamVrLogDirPermissions) {
  base::ScopedTempDir temp;
  ASSERT_TRUE(temp.CreateUniqueTempDir());

  const auto home = temp.GetPath().Append("home");
  const auto config_home = home.Append(".config");
  const auto openvr_dir = config_home.Append("openvr");
  const auto debian_steam = home.Append(".steam/debian-installation");
  const auto debian_logs = debian_steam.Append("logs");
  const auto debian_config = debian_steam.Append("config");
  const auto steam_link = home.Append(".steam/steam");
  const auto symlink_logs = steam_link.Append("logs");
  const auto env_logs = temp.GetPath().Append("custom-logs");
  const auto missing_logs = temp.GetPath().Append("future-logs");
  const auto home_link = temp.GetPath().Append("home-link");
  const auto regular_file = temp.GetPath().Append("secret-file.txt");
  const auto regular_file_link = temp.GetPath().Append("secret-file-link");
  ASSERT_TRUE(base::CreateDirectory(openvr_dir));
  ASSERT_TRUE(base::CreateDirectory(debian_logs));
  ASSERT_TRUE(base::CreateDirectory(debian_config));
  ASSERT_TRUE(base::CreateDirectory(env_logs));
  ASSERT_TRUE(base::CreateSymbolicLink(debian_steam, steam_link));
  ASSERT_TRUE(base::CreateSymbolicLink(home, home_link));
  ASSERT_TRUE(base::WriteFile(debian_config.Append("config.vdf"), ""));
  ASSERT_TRUE(base::WriteFile(regular_file, "secret"));
  ASSERT_TRUE(base::CreateSymbolicLink(regular_file, regular_file_link));

  // Simulate Ubuntu/Debian's steam-installer openvrpaths.vrpath plus unsafe,
  // non-directory, non-existent, and malformed entries.
  const auto vrpath = openvr_dir.Append("openvrpaths.vrpath");
  ASSERT_TRUE(base::WriteFile(
      vrpath,
      std::string(R"({"config":[")") + debian_config.value() +
          R"("],"log":[")" + symlink_logs.value() + R"(", ")" +
          missing_logs.value() + R"(", "/", ")" + home.value() + R"(", ")" +
          home_link.value() + R"(", ")" + config_home.value() + R"(", ")" +
          openvr_dir.value() + R"(", ")" + regular_file.value() + R"(", ")" +
          regular_file_link.value() +
          R"(", "relative/logs", "/tmp/../etc", 123, null, true, {}, [], ""]})"));

  const auto permissions =
      GetSteamVrFilePermissions(config_home, home, env_logs, base::FilePath());
  auto allows_open = [&permissions](const base::FilePath& path, int flags) {
    return std::ranges::any_of(permissions, [&](const auto& permission) {
      return permission.CheckOpen(path.value().c_str(), flags).first != nullptr;
    });
  };
  auto allows_stat = [&permissions](const base::FilePath& path) {
    return std::ranges::any_of(permissions, [&](const auto& permission) {
      return permission.CheckStatWithIntermediates(path.value().c_str()) !=
             nullptr;
    });
  };

  // openvrpaths.vrpath is read-only; Steam's config dir stays blocked.
  EXPECT_TRUE(allows_open(vrpath, O_RDONLY));
  EXPECT_FALSE(allows_open(vrpath, O_WRONLY));
  EXPECT_FALSE(allows_open(openvr_dir.Append("new.txt"), O_RDWR | O_CREAT));
  EXPECT_FALSE(allows_open(config_home.Append("other.conf"), O_RDONLY));
  EXPECT_FALSE(allows_open(config_home.Append("other.conf"), O_RDWR | O_CREAT));
  EXPECT_FALSE(allows_open(debian_config.Append("config.vdf"), O_RDONLY));

  // Both the symlinked path and resolved Debian log directory allow stat and
  // log file creation, as does a not-yet-created log directory.
  EXPECT_TRUE(allows_stat(symlink_logs));
  EXPECT_TRUE(allows_stat(debian_logs));
  EXPECT_TRUE(allows_open(debian_logs, O_RDONLY | O_DIRECTORY));
  EXPECT_TRUE(
      allows_open(debian_logs.Append("xrclient_.txt"), O_RDWR | O_CREAT));
  EXPECT_TRUE(
      allows_open(symlink_logs.Append("xrclient_.txt"), O_RDWR | O_CREAT));
  EXPECT_TRUE(allows_stat(missing_logs));
  EXPECT_TRUE(
      allows_open(missing_logs.Append("xrclient_.txt"), O_RDWR | O_CREAT));

  // Default fallback dirs and VR_LOG_PATH are also granted.
  EXPECT_TRUE(
      allows_open(openvr_dir.Append("logs/xrclient_.txt"), O_RDWR | O_CREAT));
  EXPECT_TRUE(allows_open(home.Append(".local/share/Steam/logs/xrclient_.txt"),
                          O_RDWR | O_CREAT));
  EXPECT_TRUE(allows_open(env_logs.Append("xrclient_.txt"), O_RDWR | O_CREAT));

  // Overly broad, relative, and regular-file entries are rejected.
  EXPECT_FALSE(allows_open(base::FilePath("/etc/passwd"), O_RDONLY));
  EXPECT_FALSE(allows_open(home.Append("secret.txt"), O_RDONLY));
  EXPECT_FALSE(allows_open(home_link.Append("secret.txt"), O_RDONLY));
  EXPECT_FALSE(allows_open(regular_file, O_RDONLY));
  EXPECT_FALSE(allows_open(regular_file, O_RDWR));
  EXPECT_FALSE(allows_open(regular_file_link, O_RDONLY));

  // VR_PATHREG_OVERRIDE redirects the path registry file while keeping its
  // parent directory non-writable.
  const auto override_dir = temp.GetPath().Append("override");
  const auto override_vrpath = override_dir.Append("custom.vrpath");
  const auto override_logs = override_dir.Append("logs");
  ASSERT_TRUE(base::CreateDirectory(override_logs));
  ASSERT_TRUE(base::WriteFile(
      override_vrpath, std::string(R"({"log":[")") + override_logs.value() +
                           R"(", ")" + override_dir.value() + R"("]})"));
  const auto override_perms = GetSteamVrFilePermissions(
      config_home, home, base::FilePath(), override_vrpath);
  auto allows_override_open = [&override_perms](const base::FilePath& path,
                                                int flags) {
    return std::ranges::any_of(override_perms, [&](const auto& permission) {
      return permission.CheckOpen(path.value().c_str(), flags).first != nullptr;
    });
  };
  EXPECT_TRUE(allows_override_open(override_vrpath, O_RDONLY));
  EXPECT_FALSE(allows_override_open(override_vrpath, O_WRONLY));
  EXPECT_FALSE(
      allows_override_open(override_dir.Append("new.txt"), O_RDWR | O_CREAT));
  EXPECT_TRUE(allows_override_open(override_logs.Append("xrclient_.txt"),
                                   O_RDWR | O_CREAT));
}

TEST(XrSandboxHookLinuxTest, SteamVrLogDirSymlinkedHomeAndInvalidOverrides) {
  base::ScopedTempDir temp;
  ASSERT_TRUE(temp.CreateUniqueTempDir());

  // Simulate systems where /home is a symlink (e.g. /home -> /var/home on
  // Fedora Silverblue / Bazzite).
  const auto real_home_root = temp.GetPath().Append("var/home");
  const auto real_home = real_home_root.Append("user");
  const auto real_config_home = real_home.Append(".config");
  const auto real_openvr_dir = real_config_home.Append("openvr");
  const auto symlink_home_root = temp.GetPath().Append("home");
  const auto home = symlink_home_root.Append("user");
  const auto config_home = home.Append(".config");
  const auto openvr_dir = config_home.Append("openvr");
  const auto home_link = temp.GetPath().Append("home-link");
  ASSERT_TRUE(base::CreateDirectory(real_openvr_dir));
  ASSERT_TRUE(base::CreateSymbolicLink(real_home_root, symlink_home_root));
  ASSERT_TRUE(base::CreateSymbolicLink(home, home_link));

  const auto vrpath = openvr_dir.Append("openvrpaths.vrpath");
  ASSERT_TRUE(base::WriteFile(
      vrpath, std::string(R"({"log":[")") + real_home.value() + R"(", ")" +
                  home_link.value() + R"(", ")" + real_config_home.value() +
                  R"(", ")" + real_openvr_dir.value() + R"("]})"));

  const auto permissions =
      GetSteamVrFilePermissions(config_home, home, real_home, base::FilePath());
  auto allows_open = [](const auto& perms, const base::FilePath& path,
                        int flags) {
    return std::ranges::any_of(perms, [&](const auto& permission) {
      return permission.CheckOpen(path.value().c_str(), flags).first != nullptr;
    });
  };
  EXPECT_FALSE(allows_open(permissions, real_home.Append("secret"), O_RDONLY));
  EXPECT_FALSE(allows_open(permissions, home_link.Append("secret"), O_RDONLY));
  EXPECT_FALSE(
      allows_open(permissions, real_config_home.Append("other"), O_RDONLY));
  EXPECT_FALSE(allows_open(permissions, real_openvr_dir.Append("new.txt"),
                           O_RDWR | O_CREAT));
  EXPECT_FALSE(allows_open(permissions, vrpath, O_WRONLY));

  // Invalid VR_PATHREG_OVERRIDE values (relative or containing "..") are
  // ignored rather than opening the target file or granting its logs.
  const auto override_dir = temp.GetPath().Append("override");
  const auto override_vrpath = override_dir.Append("custom.vrpath");
  const auto override_logs = override_dir.Append("logs");
  ASSERT_TRUE(base::CreateDirectory(override_logs));
  ASSERT_TRUE(base::WriteFile(
      override_vrpath,
      std::string(R"({"log":[")") + override_logs.value() + R"("]})"));

  for (const base::FilePath& bad_override :
       {base::FilePath("relative/custom.vrpath"),
        override_dir.Append("../override/custom.vrpath")}) {
    const auto bad_perms = GetSteamVrFilePermissions(
        config_home, home, base::FilePath(), bad_override);
    EXPECT_FALSE(allows_open(bad_perms, override_vrpath, O_RDONLY));
    EXPECT_FALSE(allows_open(bad_perms, override_logs.Append("xrclient_.txt"),
                             O_RDWR | O_CREAT));
  }

  // Malformed JSON in openvrpaths.vrpath is tolerated without breaking
  // default log permissions.
  const auto malformed_vrpath = override_dir.Append("malformed.vrpath");
  ASSERT_TRUE(base::WriteFile(malformed_vrpath, "{not valid json"));
  const auto malformed_perms = GetSteamVrFilePermissions(
      config_home, home, base::FilePath(), malformed_vrpath);
  EXPECT_TRUE(allows_open(malformed_perms,
                          openvr_dir.Append("logs/xrclient_.txt"),
                          O_RDWR | O_CREAT));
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
