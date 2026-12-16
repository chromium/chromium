// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gfx/linux/fontconfig_util.h"

#include <dlfcn.h>
#include <fontconfig/fontconfig.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "base/base_paths.h"
#include "base/containers/extend.h"
#include "base/containers/span.h"
#include "base/containers/span_reader.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/numerics/byte_conversions.h"
#include "base/path_service.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/zlib/zlib.h"

namespace gfx {

namespace {

struct FcConfigDeleter {
  void operator()(FcConfig* ptr) const { FcConfigDestroy(ptr); }
};
using ScopedFcConfig = std::unique_ptr<FcConfig, FcConfigDeleter>;

// Encodes an SFNT (TTF/OTF) font into a WOFF 1.0 container, compressing
// tables with zlib when compression reduces table size.
std::optional<std::vector<uint8_t>> EncodeSfntToWoff1(
    base::span<const uint8_t> sfnt,
    size_t* compressed_table_count) {
  base::SpanReader reader(sfnt);
  uint32_t sfnt_version = 0;
  uint16_t num_tables = 0;
  if (!reader.ReadU32BigEndian(sfnt_version) ||
      !reader.ReadU16BigEndian(num_tables) || num_tables == 0 ||
      !reader.Skip(6u)) {
    return std::nullopt;
  }

  struct TableRecord {
    uint32_t tag;
    uint32_t checksum;
    uint32_t offset;
    uint32_t length;
  };
  std::vector<TableRecord> records;
  records.reserve(num_tables);
  for (uint16_t i = 0; i < num_tables; ++i) {
    TableRecord rec;
    if (!reader.ReadU32BigEndian(rec.tag) ||
        !reader.ReadU32BigEndian(rec.checksum) ||
        !reader.ReadU32BigEndian(rec.offset) ||
        !reader.ReadU32BigEndian(rec.length)) {
      return std::nullopt;
    }
    if (rec.offset > sfnt.size() || rec.length > sfnt.size() - rec.offset) {
      return std::nullopt;
    }
    records.push_back(rec);
  }
  std::ranges::sort(records, {}, &TableRecord::tag);

  constexpr uint32_t kWoffHeaderSize = 44;
  constexpr uint32_t kWoffDirEntrySize = 20;
  const uint32_t woff_dir_size = uint32_t{num_tables} * kWoffDirEntrySize;
  uint32_t sfnt_total_size = 12 + uint32_t{num_tables} * 16;
  uint32_t data_offset = kWoffHeaderSize + woff_dir_size;

  std::vector<uint8_t> woff_dir;
  woff_dir.reserve(woff_dir_size);
  std::vector<uint8_t> woff_data;
  size_t compressed_count = 0;

  auto append_u32 = [](std::vector<uint8_t>& out, uint32_t v) {
    base::Extend(out, base::U32ToBigEndian(v));
  };
  auto append_u16 = [](std::vector<uint8_t>& out, uint16_t v) {
    base::Extend(out, base::U16ToBigEndian(v));
  };

  for (const TableRecord& rec : records) {
    base::span<const uint8_t> table = sfnt.subspan(rec.offset, rec.length);
    uLongf dest_len = compressBound(table.size());
    std::vector<uint8_t> compressed(dest_len);
    bool use_compressed = false;
    if (compress2(compressed.data(), &dest_len, table.data(), table.size(),
                  Z_DEFAULT_COMPRESSION) == Z_OK &&
        dest_len < table.size()) {
      compressed.resize(dest_len);
      use_compressed = true;
      ++compressed_count;
    }
    base::span<const uint8_t> payload =
        use_compressed ? base::span<const uint8_t>(compressed) : table;
    const uint32_t comp_length = static_cast<uint32_t>(payload.size());

    append_u32(woff_dir, rec.tag);
    append_u32(woff_dir, data_offset);
    append_u32(woff_dir, comp_length);
    append_u32(woff_dir, rec.length);
    append_u32(woff_dir, rec.checksum);

    base::Extend(woff_data, payload);
    const uint32_t pad = (4 - (comp_length % 4)) % 4;
    woff_data.resize(woff_data.size() + pad, 0);
    data_offset += comp_length + pad;
    sfnt_total_size += (rec.length + 3) & ~3u;
  }

  const uint32_t total_woff_size =
      kWoffHeaderSize + woff_dir_size + static_cast<uint32_t>(woff_data.size());
  std::vector<uint8_t> woff;
  woff.reserve(total_woff_size);
  base::Extend(woff, std::array<uint8_t, 4>{'w', 'O', 'F', 'F'});
  append_u32(woff, sfnt_version);
  append_u32(woff, total_woff_size);
  append_u16(woff, num_tables);
  append_u16(woff, 0);  // reserved
  append_u32(woff, sfnt_total_size);
  append_u16(woff, 1);               // majorVersion
  append_u16(woff, 0);               // minorVersion
  woff.resize(woff.size() + 20, 0);  // meta and private block fields
  base::Extend(woff, woff_dir);
  base::Extend(woff, woff_data);

  if (compressed_table_count) {
    *compressed_table_count = compressed_count;
  }
  return woff;
}

}  // namespace

TEST(FontConfigUtilTest, FcPatternAccessors) {
  ScopedFcPattern pattern(FcPatternCreate());

  const char kFamilyName[] = "sans";
  FcPatternAddString(pattern.get(), FC_FAMILY,
                     reinterpret_cast<const FcChar8*>(kFamilyName));
  const char kFileName[] = "/usr/share/fonts/arial.ttf";
  FcPatternAddString(pattern.get(), FC_FILE,
                     reinterpret_cast<const FcChar8*>(kFileName));
  const int kIndex = 42;
  FcPatternAddInteger(pattern.get(), FC_INDEX, kIndex);
  FcPatternAddInteger(pattern.get(), FC_WEIGHT, FC_WEIGHT_BOLD);
  FcPatternAddInteger(pattern.get(), FC_SLANT, FC_SLANT_ROMAN);
  FcPatternAddBool(pattern.get(), FC_SCALABLE, FcTrue);
  const char kFontFormat[] = "TrueType";
  FcPatternAddString(pattern.get(), FC_FONTFORMAT,
                     reinterpret_cast<const FcChar8*>(kFontFormat));

  EXPECT_EQ(kFamilyName, GetFontName(pattern.get()));
  EXPECT_EQ(kFileName, GetFilename(pattern.get()));
  EXPECT_EQ(kIndex, GetFontTtcIndex(pattern.get()));
  EXPECT_TRUE(IsFontBold(pattern.get()));
  EXPECT_FALSE(IsFontItalic(pattern.get()));
  EXPECT_TRUE(IsFontScalable(pattern.get()));
  EXPECT_EQ(kFontFormat, GetFontFormat(pattern.get()));
}

TEST(FontConfigUtilTest, GetFontPathWithSysRoot) {
  ScopedFcPattern pattern(FcPatternCreate());

  // Save the old sysroot, if specified.
  std::string old_sysroot;
  const FcChar8* old_sysroot_ptr = FcConfigGetSysRoot(nullptr);
  if (old_sysroot_ptr)
    old_sysroot = reinterpret_cast<const char*>(old_sysroot_ptr);

  // Override the sysroot.
  base::FilePath sysroot("/var/opt/fonts");
  FcConfigSetSysRoot(nullptr, reinterpret_cast<const FcChar8*>(
                                  sysroot.AsUTF8Unsafe().c_str()));

  // Validate that path are relative to sysroot.
  const char kFileName[] = "fonts/arial.ttf";
  FcPatternAddString(pattern.get(), FC_FILE,
                     reinterpret_cast<const FcChar8*>(kFileName));
  const char kExpectedFileName[] = "/var/opt/fonts/fonts/arial.ttf";
  EXPECT_EQ(base::FilePath(kExpectedFileName), GetFontPath(pattern.get()));

  // Restore the old sysroot, if specified.
  if (old_sysroot_ptr) {
    FcConfigSetSysRoot(nullptr,
                       reinterpret_cast<const FcChar8*>(old_sysroot.c_str()));
  }
}

TEST(FontConfigUtilTest, GetFontPathWithoutSysRoot) {
  ScopedFcPattern pattern(FcPatternCreate());

  // Save the old sysroot, if specified.
  std::string old_sysroot;
  const FcChar8* old_sysroot_ptr = FcConfigGetSysRoot(nullptr);
  if (old_sysroot_ptr)
    old_sysroot = reinterpret_cast<const char*>(old_sysroot_ptr);

  // Override (remove) the sysroot.
  FcConfigSetSysRoot(nullptr, nullptr);

  // Check that the filename is not changed without a sysroot present.
  const char kFileName[] = "/var/opt/font/fonts/arial.ttf";
  FcPatternAddString(pattern.get(), FC_FILE,
                     reinterpret_cast<const FcChar8*>(kFileName));
  EXPECT_EQ(base::FilePath(kFileName), GetFontPath(pattern.get()));

  // Restore the old sysroot, if specified.
  if (old_sysroot_ptr) {
    FcConfigSetSysRoot(nullptr,
                       reinterpret_cast<const FcChar8*>(old_sysroot.c_str()));
  }
}

TEST(FontConfigUtilTest, GetFontRenderParamsFromFcPatternWithEmptyPattern) {
  ScopedFcPattern pattern(FcPatternCreate());

  FontRenderParams params;
  GetFontRenderParamsFromFcPattern(pattern.get(), &params);

  FontRenderParams empty_params;
  EXPECT_EQ(params, empty_params);
}

TEST(FontConfigUtilTest, GetFontRenderParamsFromFcPatternWithFalseValues) {
  ScopedFcPattern pattern(FcPatternCreate());
  FcPatternAddBool(pattern.get(), FC_ANTIALIAS, FcFalse);
  FcPatternAddBool(pattern.get(), FC_AUTOHINT, FcFalse);
  FcPatternAddBool(pattern.get(), FC_EMBEDDED_BITMAP, FcFalse);

  FontRenderParams params;
  GetFontRenderParamsFromFcPattern(pattern.get(), &params);

  FontRenderParams expected_params;
  expected_params.antialiasing = false;
  expected_params.autohinter = false;
  expected_params.use_bitmaps = false;
  EXPECT_EQ(params, expected_params);
}

TEST(FontConfigUtilTest, GetFontRenderParamsFromFcPatternWithValues) {
  ScopedFcPattern pattern(FcPatternCreate());
  FcPatternAddBool(pattern.get(), FC_ANTIALIAS, FcTrue);
  FcPatternAddBool(pattern.get(), FC_AUTOHINT, FcTrue);
  FcPatternAddInteger(pattern.get(), FC_HINT_STYLE, FC_HINT_MEDIUM);
  FcPatternAddBool(pattern.get(), FC_EMBEDDED_BITMAP, FcTrue);
  FcPatternAddInteger(pattern.get(), FC_RGBA, FC_RGBA_RGB);

  FontRenderParams params;
  GetFontRenderParamsFromFcPattern(pattern.get(), &params);

  FontRenderParams expected_params;
  expected_params.antialiasing = true;
  expected_params.autohinter = true;
  expected_params.hinting = FontRenderParams::HINTING_MEDIUM;
  expected_params.use_bitmaps = true;
  expected_params.subpixel_rendering = FontRenderParams::SUBPIXEL_RENDERING_RGB;

  EXPECT_EQ(params, expected_params);
}

TEST(FontConfigUtilTest, InitializeGlobalFontConfigAsync) {
  InitializeGlobalFontConfigAsync();
  EXPECT_NE(GetGlobalFontConfig(), nullptr);
}

#if defined(FC_CHROMIUM_RENAME_EXPORTS)
// In component builds, the bundled fontconfig library must export its API only
// as chromium_Fc*. If it exported the standard Fc* names, the system cairo and
// pango that GTK loads would bind to a mix of the bundled and the system
// fontconfig and crash (https://crbug.com/583829716).
TEST(FontConfigUtilTest, BundledFontconfigDoesNotExportStandardNames) {
  Dl_info info;
  ASSERT_NE(dladdr(reinterpret_cast<void*>(&FcPatternCreate), &info), 0);
  void* library = dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD);
  ASSERT_NE(library, nullptr);
  EXPECT_NE(dlsym(library, "chromium_FcPatternCreate"), nullptr);
  EXPECT_EQ(dlsym(library, "FcPatternCreate"), nullptr);
  EXPECT_EQ(dlsym(library, "FcFontMatch"), nullptr);
  dlclose(library);
}
#endif

TEST(FontConfigUtilTest, ScanWoff1FontExtractsMetadata) {
  base::FilePath exe_dir;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &exe_dir));
  std::optional<std::vector<uint8_t>> ttf =
      base::ReadFileToBytes(exe_dir.AppendASCII("test_fonts/Ahem.ttf"));
  ASSERT_TRUE(ttf.has_value());

  size_t compressed_tables = 0;
  std::optional<std::vector<uint8_t>> woff =
      EncodeSfntToWoff1(*ttf, &compressed_tables);
  ASSERT_TRUE(woff.has_value());
  ASSERT_GT(compressed_tables, 0u);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath woff_path = temp_dir.GetPath().AppendASCII("ahem.woff");
  ASSERT_TRUE(base::WriteFile(woff_path, *woff));

  ScopedFcConfig config(FcConfigCreate());
  ASSERT_NE(config, nullptr);
  FcConfigSetSysRoot(config.get(), nullptr);
  ASSERT_TRUE(FcConfigAppFontAddFile(
      config.get(),
      reinterpret_cast<const FcChar8*>(woff_path.AsUTF8Unsafe().c_str())));

  FcFontSet* fonts = FcConfigGetFonts(config.get(), FcSetApplication);
  ASSERT_NE(fonts, nullptr);
  ASSERT_EQ(fonts->nfont, 1);
  ASSERT_NE(fonts->fonts, nullptr);

  FcPattern* pattern = *fonts->fonts;
  EXPECT_EQ(GetFontName(pattern), "Ahem");

  FcCharSet* charset = nullptr;
  ASSERT_EQ(FcPatternGetCharSet(pattern, FC_CHARSET, 0, &charset),
            FcResultMatch);
  EXPECT_TRUE(FcCharSetHasChar(charset, 'A'));

#if defined(FC_FONT_WRAPPER)
  FcChar8* wrapper = nullptr;
  ASSERT_EQ(FcPatternGetString(pattern, FC_FONT_WRAPPER, 0, &wrapper),
            FcResultMatch);
  EXPECT_STREQ(reinterpret_cast<const char*>(wrapper), "WOFF");
#endif
}

}  // namespace gfx
