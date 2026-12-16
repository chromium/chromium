// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/child/font_data/font_data_manager.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/run_loop.h"
#include "base/strings/cstring_view.h"
#include "base/strings/string_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "components/services/font_data/public/mojom/font_data_service.mojom.h"
#include "content/common/features.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "skia/ext/font_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkFontMgr.h"
#include "third_party/skia/include/core/SkFourByteTag.h"
#include "third_party/skia/include/core/SkTypeface.h"

namespace content {

namespace {

#if BUILDFLAG(IS_WIN)
constexpr base::cstring_view kTestFamilyName = "Segoe UI";
#elif BUILDFLAG(IS_ANDROID)
constexpr base::cstring_view kTestFamilyName = "sans-serif";
#else
constexpr base::cstring_view kTestFamilyName = "Arimo";
#endif

std::string GetColorEmojiFamilyName(SkFontStyle style) {
#if BUILDFLAG(IS_WIN)
  return "Segoe UI Emoji";
#elif BUILDFLAG(IS_ANDROID)
  // On Android, Noto Color Emoji is an unnamed fallback family in `fonts.xml`
  // whose synthetic name (e.g. "91##fallback") varies across OS/OEM builds.
  const char* kEmojiLocales[] = {"und-Zsye"};
  constexpr SkUnichar kGrinningFace = 0x1F600;
  sk_sp<SkTypeface> typeface =
      skia::DefaultFontMgr()->matchFamilyStyleCharacter(
          nullptr, style, kEmojiLocales, 1, kGrinningFace);
  if (!typeface) {
    return {};
  }
  SkString family_name;
  typeface->getFamilyName(&family_name);
  return std::string(family_name.data(), family_name.size());
#else
  return "Noto Color Emoji";
#endif
}

// Wrapper that implements FontDataService interface for unit tests purposes.
// Replaces the mojo receiver in FontDataManager to track call counts and
// simulate responses.
class TestFontServiceApp : public font_data_service::mojom::FontDataService {
 public:
  TestFontServiceApp() = default;
  TestFontServiceApp(const TestFontServiceApp&) = delete;
  TestFontServiceApp& operator=(const TestFontServiceApp&) = delete;

  mojo::PendingRemote<font_data_service::mojom::FontDataService>
  CreateRemote() {
    mojo::PendingRemote<font_data_service::mojom::FontDataService> proxy;
    receivers_.Add(this, proxy.InitWithNewPipeAndPassReceiver());
    return proxy;
  }

  void ClearReceivers() { receivers_.Clear(); }

  void MatchFamilyName(const std::string& family_name,
                       font_data_service::mojom::TypefaceStylePtr style,
                       MatchFamilyNameCallback callback) override {
    if (unmatched_family_ &&
        base::EqualsCaseInsensitiveASCII(family_name, *unmatched_family_)) {
      match_family_call_count_++;
      last_match_family_name_ = family_name;
      std::move(callback).Run(
          font_data_service::mojom::MatchFamilyNameResponse::NewFailure(
              font_data_service::mojom::MatchFamilyNameFailure::kNoSuchFamily));
      return;
    }
    font_data_service::mojom::MatchFamilyNameResultPtr result =
        MakeResult(family_name, std::move(style));
    if (!result) {
      std::move(callback).Run(
          font_data_service::mojom::MatchFamilyNameResponse::NewFailure(
              font_data_service::mojom::MatchFamilyNameFailure::kNoMatch));
      return;
    }
    std::move(callback).Run(
        font_data_service::mojom::MatchFamilyNameResponse::NewResult(
            std::move(result)));
  }

  // Builds the reply for a family match. Every request answered this way,
  // including MatchFamilyNameCharacter and LegacyMakeTypeface, counts towards
  // match_family_call_count().
  font_data_service::mojom::MatchFamilyNameResultPtr MakeResult(
      const std::string& family_name,
      font_data_service::mojom::TypefaceStylePtr style) {
    match_family_call_count_++;
    last_match_family_name_ = family_name;
    if (fail_match_family_) {
      return nullptr;
    }

    int ttc_index = 0;
    SkFontStyle font_style(style->weight, style->width,
                           static_cast<SkFontStyle::Slant>(style->slant));
    const std::string& family_to_match =
        matched_family_name_.empty() ? family_name : matched_family_name_;
    sk_sp<SkTypeface> typeface = skia::MakeTypefaceFromName(
        family_to_match.empty() ? nullptr : family_to_match.c_str(),
        font_style);
    if (!typeface) {
      return nullptr;
    }
    std::unique_ptr<SkStreamAsset> asset = typeface->openStream(&ttc_index);
    auto result = font_data_service::mojom::MatchFamilyNameResult::New();
    result->ttc_index = ttc_index;
    result->typeface_id = typeface->uniqueID();
#if BUILDFLAG(IS_ANDROID)
    SkString sk_family_name;
    typeface->getFamilyName(&sk_family_name);
    result->family_name.assign(sk_family_name.data(), sk_family_name.size());
#endif
    const int axis_count = typeface->getVariationDesignPosition({});
    if (axis_count > 0) {
      std::vector<SkFontArguments::VariationPosition::Coordinate>
          coordinate_list(axis_count);
      if (typeface->getVariationDesignPosition(coordinate_list) > 0) {
        auto variation_position =
            font_data_service::mojom::VariationPosition::New();
        for (const auto& coordinate : coordinate_list) {
          auto coordinate_result = font_data_service::mojom::Coordinate::New();
          coordinate_result->axis = coordinate.axis;
          coordinate_result->value = coordinate.value;
          variation_position->coordinates.push_back(
              std::move(coordinate_result));
        }
        variation_position->coordinateCount = axis_count;
        result->variation_position = std::move(variation_position);
      }
    }

    if (use_memory_fallback_) {
      memory_map_region_ =
          base::ReadOnlySharedMemoryRegion::Create(asset->getLength());
      EXPECT_TRUE(memory_map_region_.IsValid());

      size_t bytes_read = asset->read(memory_map_region_.mapping.data(),
                                      memory_map_region_.mapping.size());
      EXPECT_EQ(bytes_read, asset->getLength());
      font_data_service::mojom::TypefaceDataPtr typeface_data =
          font_data_service::mojom::TypefaceData::NewRegion(
              memory_map_region_.region.Duplicate());
      EXPECT_TRUE(typeface_data->get_region().IsValid());
      result->typeface_data = std::move(typeface_data);
    } else {
      SkString font_path;
      typeface->getResourceName(&font_path);
      auto file_path = base::FilePath::FromUTF8Unsafe(font_path.c_str());
      base::File font_file =
          base::File(file_path, base::File::FLAG_OPEN | base::File::FLAG_READ |
                                    base::File::FLAG_WIN_EXCLUSIVE_WRITE);
      result->typeface_data =
          font_data_service::mojom::TypefaceData::NewFontFile(
              font_data_service::mojom::TypefaceFile::New(
                  std::move(font_file), GetUniqueFileId(file_path)));
    }
    return result;
  }

  void MatchFamilyNameCharacter(
      const std::string& family_name,
      font_data_service::mojom::TypefaceStylePtr style,
      const std::vector<std::string>& bcp47s,
      int32_t character,
      MatchFamilyNameCharacterCallback callback) override {
    ++match_family_character_call_count_;
    last_match_family_character_call_bcp47s_ = bcp47s;
    last_match_family_character_call_character_ = character;
    std::move(callback).Run(MakeResult(family_name, std::move(style)));
  }

  void GetAllFamilyNames(GetAllFamilyNamesCallback callback) override {
    std::vector<std::string> names{"First Font", "Other Font"};
    std::move(callback).Run(std::move(names));
  }

  void LegacyMakeTypeface(const std::optional<std::string>& family_name,
                          font_data_service::mojom::TypefaceStylePtr style,
                          LegacyMakeTypefaceCallback callback) override {
    // This isn't usually implemented in terms of MatchFamilyName, but this
    // mock's MatchFamilyName always returns a typeface so it's fine to do this
    // in this case. The important bit is that `LegacyMakeTypeface` return a
    // font when passed a `null` font family name, which is the default font in
    // real code.
    ++legacy_make_typeface_call_count_;
    std::move(callback).Run(
        MakeResult(family_name ? *family_name : "", std::move(style)));
  }

#if BUILDFLAG(IS_WIN)
  void MatchLocalFont(const std::string& font_unique_name,
                      MatchLocalFontCallback callback) override {
    // Required stub: the Mojo interface now includes MatchLocalFont as a pure
    // virtual method. Return null since this mock does not need real matching.
    std::move(callback).Run(nullptr);
  }
#endif

  size_t match_family_call_count() const { return match_family_call_count_; }
  const std::string& last_match_family_name() const {
    return last_match_family_name_;
  }
  size_t match_family_character_call_count() const {
    return match_family_character_call_count_;
  }
  const std::vector<std::string>& last_match_family_character_call_bcp47s()
      const {
    return last_match_family_character_call_bcp47s_;
  }
  int32_t last_match_family_character_call_character() const {
    return last_match_family_character_call_character_;
  }
  size_t legacy_make_typeface_call_count() const {
    return legacy_make_typeface_call_count_;
  }
  void set_use_memory_fallback(bool fallback) {
    use_memory_fallback_ = fallback;
  }
  void set_fail_match_family(bool fail) { fail_match_family_ = fail; }
  void set_matched_family_name(std::string family_name) {
    matched_family_name_ = std::move(family_name);
  }
  void set_unmatched_family(const std::string& family_name) {
    unmatched_family_ = family_name;
  }

  size_t GetUniqueFileId(base::FilePath path) {
    size_t new_id = unique_path_ids_.size() + 1;
    auto [it, inserted] = unique_path_ids_.try_emplace(path, new_id);
    return it->second;
  }

 private:
  mojo::ReceiverSet<font_data_service::mojom::FontDataService> receivers_;
  size_t match_family_call_count_ = 0;
  std::string last_match_family_name_;
  size_t match_family_character_call_count_ = 0;
  std::vector<std::string> last_match_family_character_call_bcp47s_;
  int32_t last_match_family_character_call_character_;
  size_t legacy_make_typeface_call_count_ = 0;
  bool fail_match_family_ = false;
  std::string matched_family_name_;
  std::optional<std::string> unmatched_family_;
  base::MappedReadOnlyRegion memory_map_region_;
  bool use_memory_fallback_ = false;
  std::map<base::FilePath, size_t> unique_path_ids_;
};

// Wrapper class used to verify SkFontArguments in FontDataManager.
class TestFontDataManager : public font_data_service::FontDataManager {
 public:
  TestFontDataManager(int expected_coordinate_count,
                      int expected_ttc_index,
                      SkFourByteTag expected_first_coordinate_axis,
                      int expected_first_coordinate_value)
      : expected_coordinate_count_(expected_coordinate_count),
        expected_ttc_index_(expected_ttc_index),
        expected_first_coordinate_axis_(expected_first_coordinate_axis),
        expected_first_coordinate_value_(expected_first_coordinate_value) {}
  TestFontDataManager() = delete;
  TestFontDataManager(const TestFontServiceApp&) = delete;
  TestFontDataManager& operator=(const TestFontServiceApp&) = delete;

  sk_sp<SkTypeface> onMakeFromStreamArgs(
      std::unique_ptr<SkStreamAsset> asset,
      const SkFontArguments& font_arguments) const override {
    EXPECT_EQ(expected_coordinate_count_,
              font_arguments.getVariationDesignPosition().coordinateCount);
    if (font_arguments.getVariationDesignPosition().coordinateCount > 0) {
      EXPECT_EQ(font_arguments.getVariationDesignPosition().coordinates[0].axis,
                expected_first_coordinate_axis_);
      EXPECT_EQ(
          font_arguments.getVariationDesignPosition().coordinates[0].value,
          expected_first_coordinate_value_);
    }
    EXPECT_EQ(expected_ttc_index_, font_arguments.getCollectionIndex());
    return font_data_service::FontDataManager::onMakeFromStreamArgs(
        std::move(asset), font_arguments);
  }

 private:
  int expected_coordinate_count_;
  int expected_ttc_index_;
  SkFourByteTag expected_first_coordinate_axis_;
  int expected_first_coordinate_value_;
};

class FontDataManagerUnitTestBase : public testing::Test {
 protected:
  FontDataManagerUnitTestBase()
      : skia_font_manager_(sk_make_sp<font_data_service::FontDataManager>()) {
    skia_font_manager_->SetFontServiceForTesting(
        test_font_data_service_app_.CreateRemote());
  }

#if BUILDFLAG(IS_WIN)
  void TearDown() override {
    if (!prewarmer_initialized_) {
      return;
    }

    base::RunLoop run_loop;
    skia_font_manager_->ShutdownPrewarmerForTesting(run_loop.QuitClosure());
    run_loop.Run();
  }

  void InitializePrewarmer() {
    skia_font_manager_->InitializePrewarmerForTesting(
        test_font_data_service_app_.CreateRemote());
    prewarmer_initialized_ = true;
  }
#endif

  base::test::TaskEnvironment task_environment_;
  TestFontServiceApp test_font_data_service_app_;
  sk_sp<font_data_service::FontDataManager> skia_font_manager_;
#if BUILDFLAG(IS_WIN)
  bool prewarmer_initialized_ = false;
#endif
};

class FontDataManagerUnitTest : public FontDataManagerUnitTestBase,
                                public testing::WithParamInterface<bool> {
 protected:
  FontDataManagerUnitTest() {
    test_font_data_service_app_.set_use_memory_fallback(use_memory_fallback());
  }

  bool use_memory_fallback() const { return GetParam(); }
};

using FontDataManagerDeathTest = FontDataManagerUnitTestBase;

#if BUILDFLAG(IS_WIN)
TEST_P(FontDataManagerUnitTest, PrewarmFamilyCachesTypeface) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kFontDataManagerPrewarming);
  base::cstring_view family_name = kTestFamilyName;
  InitializePrewarmer();

  base::RunLoop run_loop;
  skia_font_manager_->PrewarmFamilyForTesting(
      blink::WebString::FromUtf8(family_name), run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);

  sk_sp<SkTypeface> result =
      skia_font_manager_->matchFamilyStyle(family_name.data(), SkFontStyle());
  EXPECT_TRUE(result);
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);
}

TEST_P(FontDataManagerUnitTest, FailedPrewarmDoesNotCacheFailure) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kFontDataManagerPrewarming);
  base::cstring_view family_name = kTestFamilyName;
  InitializePrewarmer();
  test_font_data_service_app_.set_fail_match_family(true);

  base::RunLoop run_loop;
  skia_font_manager_->PrewarmFamilyForTesting(
      blink::WebString::FromUtf8(family_name), run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);

  test_font_data_service_app_.set_fail_match_family(false);
  sk_sp<SkTypeface> result =
      skia_font_manager_->matchFamilyStyle(family_name.data(), SkFontStyle());
  EXPECT_TRUE(result);
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 2u);
}

TEST_F(FontDataManagerDeathTest, PrewarmingRequiresEnabledFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kFontDataManagerPrewarming);

  EXPECT_DEATH_IF_SUPPORTED(
      skia_font_manager_->PrewarmFamilyForTesting(
          blink::WebString::FromUtf8("Unused Font"), base::OnceClosure()),
      "");
}
#endif  // BUILDFLAG(IS_WIN)

TEST_P(FontDataManagerUnitTest, MatchFamilyStyle) {
  SkFontStyle style(400, 5, SkFontStyle::kUpright_Slant);
  base::cstring_view family_name = kTestFamilyName;
  sk_sp<SkTypeface> expected_typeface =
      skia::MakeTypefaceFromName(family_name.data(), style);

  // Test the initial typeface matches family name and font style.
  sk_sp<SkTypeface> result =
      skia_font_manager_->matchFamilyStyle(family_name.data(), style);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->fontStyle(), expected_typeface->fontStyle());
  SkString result_family_name;
  result->getFamilyName(&result_family_name);
  EXPECT_STREQ(result_family_name.c_str(), family_name.data());
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);

  // Test that the cache works.
  // Same style.
  size_t mapped_files_count_before =
      skia_font_manager_->GetMappedFilesCountForTesting();
  EXPECT_EQ(mapped_files_count_before, use_memory_fallback() ? 0u : 1u);
  result = skia_font_manager_->matchFamilyStyle(family_name.data(), style);
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);
  EXPECT_EQ(skia_font_manager_->GetMappedFilesCountForTesting(),
            mapped_files_count_before);

  // Test with a different style.
  SkFontStyle bold_style(700, 5, SkFontStyle::kUpright_Slant);
  result = skia_font_manager_->matchFamilyStyle(family_name.data(), bold_style);
  EXPECT_EQ(result->fontStyle(), bold_style);
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 2u);

  // Test with a different family name and legacy method.
#if BUILDFLAG(IS_WIN)
  family_name = "Arial";
#elif BUILDFLAG(IS_ANDROID)
  family_name = "serif";
#else
  family_name = "Tinos";
#endif
  result = skia_font_manager_->legacyMakeTypeface(family_name.data(), style);
  ASSERT_TRUE(result);
  result->getFamilyName(&result_family_name);
  EXPECT_STREQ(result_family_name.c_str(), family_name.data());
  EXPECT_EQ(test_font_data_service_app_.legacy_make_typeface_call_count(), 1u);

  // Test that the cache works.
  // Same style.
  result = skia_font_manager_->matchFamilyStyle(family_name.data(), style);
  result->getFamilyName(&result_family_name);
  EXPECT_STREQ(result_family_name.c_str(), family_name.data());
  EXPECT_EQ(test_font_data_service_app_.legacy_make_typeface_call_count(), 1u);
}

TEST_P(FontDataManagerUnitTest, MatchFamilyStyleColorEmoji) {
  const SkFontStyle style(400, 5, SkFontStyle::kUpright_Slant);
  const std::string emoji_family_name = GetColorEmojiFamilyName(style);
  ASSERT_FALSE(emoji_family_name.empty());

  const sk_sp<SkTypeface> expected_typeface =
      skia::MakeTypefaceFromName(emoji_family_name.c_str(), style);
  ASSERT_TRUE(expected_typeface);

  const sk_sp<SkTypeface> result =
      skia_font_manager_->matchFamilyStyle(emoji_family_name.c_str(), style);
  ASSERT_TRUE(result);

  SkString result_family_name;
  result->getFamilyName(&result_family_name);
  EXPECT_STREQ(result_family_name.c_str(), emoji_family_name.c_str());

  // Both text-default (U+263A) and emoji-default (U+1F600) codepoints must
  // resolve to the same non-zero glyph IDs as the direct SkFontMgr typeface.
  constexpr SkUnichar kWhiteSmilingFace = 0x263A;
  constexpr SkUnichar kGrinningFace = 0x1F600;
  EXPECT_NE(result->unicharToGlyph(kWhiteSmilingFace), 0);
  EXPECT_EQ(result->unicharToGlyph(kWhiteSmilingFace),
            expected_typeface->unicharToGlyph(kWhiteSmilingFace));
  EXPECT_NE(result->unicharToGlyph(kGrinningFace), 0);
  EXPECT_EQ(result->unicharToGlyph(kGrinningFace),
            expected_typeface->unicharToGlyph(kGrinningFace));

  EXPECT_GT(result->countTables(), 0);
  EXPECT_EQ(result->countTables(), expected_typeface->countTables());
}

TEST_P(FontDataManagerUnitTest, MatchFamilyStyleCacheIgnoresAsciiCase) {
  const SkFontStyle style(400, 5, SkFontStyle::kUpright_Slant);
#if BUILDFLAG(IS_WIN)
  constexpr char kFamilyName[] = "Segoe UI";
#elif BUILDFLAG(IS_ANDROID)
  constexpr char kFamilyName[] = "Sans-Serif";
#else
  constexpr char kFamilyName[] = "Arimo";
#endif

  const sk_sp<SkTypeface> mixed_case_result =
      skia_font_manager_->matchFamilyStyle(kFamilyName, style);
  ASSERT_TRUE(mixed_case_result);
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);

  const std::string lowercase_family = base::ToLowerASCII(kFamilyName);
  ASSERT_NE(lowercase_family, kFamilyName);

  const sk_sp<SkTypeface> lowercase_result =
      skia_font_manager_->matchFamilyStyle(lowercase_family.c_str(), style);
  ASSERT_TRUE(lowercase_result);
  EXPECT_EQ(lowercase_result->uniqueID(), mixed_case_result->uniqueID());
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);
}

TEST_P(FontDataManagerUnitTest, MatchFamilyStyleCacheIgnoresUnicodeCase) {
  const SkFontStyle style(400, 5, SkFontStyle::kUpright_Slant);
  constexpr char kUppercaseFamilyName[] = "СКОРБЬ СХОДИТ ЩЕДРОТ";
  constexpr char kLowercaseFamilyName[] = "скорбь сходит щедрот";
  test_font_data_service_app_.set_matched_family_name(
      std::string(kTestFamilyName));

  const sk_sp<SkTypeface> uppercase_result =
      skia_font_manager_->matchFamilyStyle(kUppercaseFamilyName, style);
  ASSERT_TRUE(uppercase_result);
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);
  EXPECT_EQ(test_font_data_service_app_.last_match_family_name(),
            kUppercaseFamilyName);

  const sk_sp<SkTypeface> lowercase_result =
      skia_font_manager_->matchFamilyStyle(kLowercaseFamilyName, style);
  ASSERT_TRUE(lowercase_result);
  EXPECT_EQ(lowercase_result->uniqueID(), uppercase_result->uniqueID());
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);
}

// A family the service has no font for is remembered by name, so asking for
// it again in another style does not go back to the service. Families it can
// find are still requested once per style.
TEST_P(FontDataManagerUnitTest, UnmatchedFamilyIsCachedForAllStyles) {
  test_font_data_service_app_.set_unmatched_family("Font From Elsewhere");
  SkFontStyle style(400, 5, SkFontStyle::kUpright_Slant);
  SkFontStyle bold_style(700, 5, SkFontStyle::kUpright_Slant);
  SkFontStyle italic_style(400, 5, SkFontStyle::kItalic_Slant);

  EXPECT_FALSE(
      skia_font_manager_->matchFamilyStyle("Font From Elsewhere", style));
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);
  EXPECT_FALSE(
      skia_font_manager_->matchFamilyStyle("Font From Elsewhere", style));
  EXPECT_FALSE(
      skia_font_manager_->matchFamilyStyle("Font From Elsewhere", bold_style));
  EXPECT_FALSE(skia_font_manager_->matchFamilyStyle("Font From Elsewhere",
                                                    italic_style));
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);

  base::cstring_view family_name = kTestFamilyName;
  EXPECT_TRUE(skia_font_manager_->matchFamilyStyle(family_name.data(), style));
  EXPECT_TRUE(
      skia_font_manager_->matchFamilyStyle(family_name.data(), bold_style));
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 3u);
}

// kNoMatch only concerns the requested style; other styles of the family are
// still asked for.
TEST_P(FontDataManagerUnitTest, NoMatchIsCachedPerStyle) {
  test_font_data_service_app_.set_fail_match_family(true);
  SkFontStyle style(400, 5, SkFontStyle::kUpright_Slant);
  SkFontStyle bold_style(700, 5, SkFontStyle::kUpright_Slant);

  EXPECT_FALSE(skia_font_manager_->matchFamilyStyle("Some Family", style));
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);
  EXPECT_FALSE(skia_font_manager_->matchFamilyStyle("Some Family", bold_style));
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 2u);
  EXPECT_FALSE(skia_font_manager_->matchFamilyStyle("Some Family", style));
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 2u);
}

TEST_P(FontDataManagerUnitTest, UnmatchedFamilyCacheIgnoresCase) {
  test_font_data_service_app_.set_unmatched_family("Font From Elsewhere");

  EXPECT_FALSE(skia_font_manager_->matchFamilyStyle(
      "Font From Elsewhere", SkFontStyle(400, 5, SkFontStyle::kUpright_Slant)));
  EXPECT_FALSE(skia_font_manager_->matchFamilyStyle(
      "font from elsewhere", SkFontStyle(700, 5, SkFontStyle::kItalic_Slant)));
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);
}

#if BUILDFLAG(IS_WIN)
TEST_P(FontDataManagerUnitTest, PrewarmSkipsUnmatchedFamily) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kFontDataManagerPrewarming);
  InitializePrewarmer();
  test_font_data_service_app_.set_unmatched_family("Font From Elsewhere");

  base::RunLoop first;
  skia_font_manager_->PrewarmFamilyForTesting(
      blink::WebString::FromUtf8("Font From Elsewhere"), first.QuitClosure());
  first.Run();
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);

  base::RunLoop second;
  skia_font_manager_->PrewarmFamilyForTesting(
      blink::WebString::FromUtf8("Font From Elsewhere"), second.QuitClosure());
  second.Run();
  EXPECT_FALSE(skia_font_manager_->matchFamilyStyle(
      "Font From Elsewhere", SkFontStyle(700, 5, SkFontStyle::kUpright_Slant)));
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);
}
#endif  // BUILDFLAG(IS_WIN)

TEST_P(FontDataManagerUnitTest, LegacyMakeTypefaceNullFamilyName) {
  SkFontStyle style(400, 5, SkFontStyle::kUpright_Slant);

  sk_sp<SkTypeface> result =
      skia_font_manager_->legacyMakeTypeface(nullptr, style);
  SkString result_family_name;
  result->getFamilyName(&result_family_name);
  EXPECT_GT(result_family_name.size(), 0UL);
  EXPECT_EQ(test_font_data_service_app_.legacy_make_typeface_call_count(), 1u);
}

// TODO(crbug.com/462090356): Find an available font in Linux/ChromeOS with
// multiples axes.
#if BUILDFLAG(IS_WIN)
TEST_P(FontDataManagerUnitTest, FontArgumentTest) {
  // Bahnschrift is a font family with 2 axes hence coordinate count should
  // be 2.
  SkFourByteTag axis =
      SkSetFourByteTag('w', 'g', 'h', 't');  // Tag for "Weight"
  int font_weight = 400;
  auto font_manager = sk_make_sp<TestFontDataManager>(2, 0, axis, font_weight);
  font_manager->SetFontServiceForTesting(
      test_font_data_service_app_.CreateRemote());
  base::cstring_view family_name = "Bahnschrift";
  SkString result_family_name;
  sk_sp<SkTypeface> result = font_manager->matchFamilyStyle(
      family_name.data(), {font_weight, 5, SkFontStyle::kUpright_Slant});
  result->getFamilyName(&result_family_name);
  EXPECT_STREQ(result_family_name.c_str(), family_name.data());
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);
}
#endif

TEST_P(FontDataManagerUnitTest, MakeFromData) {
  SkFontStyle style(400, 5, SkFontStyle::kUpright_Slant);
  base::cstring_view family_name = kTestFamilyName;
  int ttc_index = 0;
  sk_sp<SkTypeface> typeface =
      skia::MakeTypefaceFromName(family_name.data(), style);
  std::unique_ptr<SkStreamAsset> asset = typeface->openStream(&ttc_index);
  sk_sp<SkTypeface> result = skia_font_manager_->makeFromData(
      SkData::MakeFromStream(asset.get(), asset->getLength()), 0);
  ASSERT_TRUE(result);

  SkString result_family_name;
  result->getFamilyName(&result_family_name);
#if BUILDFLAG(IS_ANDROID)
  // `makeFromData()` parses the raw font stream directly, so it reports the
  // embedded font-file family name (e.g. "Roboto") rather than the `fonts.xml`
  // logical name ("sans-serif").
  EXPECT_FALSE(result_family_name.isEmpty());
#else
  EXPECT_STREQ(result_family_name.c_str(), family_name.data());
#endif
  EXPECT_EQ(result->countGlyphs(), typeface->countGlyphs());
  EXPECT_EQ(result->countTables(), typeface->countTables());
}

TEST_P(FontDataManagerUnitTest, MatchFamilyStyleCharacter) {
  SkFontStyle style(400, 5, SkFontStyle::kUpright_Slant);
  SkUnichar uni_char = 0x0041;  // 'A'
  base::cstring_view family_name = kTestFamilyName;
  sk_sp<SkTypeface> expected_typeface =
      skia::MakeTypefaceFromName(family_name.data(), style);

  // Test the initial typeface matches family name and font style.
  const char kChineseBcp47[] = "zh";
  const char* kBcp47Array[] = {kChineseBcp47};
  sk_sp<SkTypeface> result = skia_font_manager_->matchFamilyStyleCharacter(
      family_name.data(), style, kBcp47Array, 1, uni_char);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->fontStyle(), expected_typeface->fontStyle());
  SkString result_family_name;
  result->getFamilyName(&result_family_name);
  EXPECT_STREQ(result_family_name.c_str(), family_name.data());
  EXPECT_EQ(test_font_data_service_app_.match_family_call_count(), 1u);

  std::vector<std::string> kExpectedBcp47s{"zh"};
  EXPECT_EQ(
      test_font_data_service_app_.last_match_family_character_call_character(),
      uni_char);
  EXPECT_EQ(
      test_font_data_service_app_.last_match_family_character_call_bcp47s(),
      kExpectedBcp47s);
}

TEST_P(FontDataManagerUnitTest, MatchFamilyStyleCharacterCachesTypeface) {
  const SkFontStyle style(400, 5, SkFontStyle::kUpright_Slant);
  const SkFontStyle bold_style(700, 5, SkFontStyle::kUpright_Slant);
  const char* kBcp47Array[] = {"en"};
  base::cstring_view family_name = kTestFamilyName;

  // Repeated matches resolving to the same browser typeface_id return the exact
  // same SkTypeface instance.
  sk_sp<SkTypeface> first = skia_font_manager_->matchFamilyStyleCharacter(
      family_name.data(), style, kBcp47Array, 1, 'A');
  sk_sp<SkTypeface> second = skia_font_manager_->matchFamilyStyleCharacter(
      family_name.data(), style, kBcp47Array, 1, 'B');
  ASSERT_TRUE(first);
  EXPECT_EQ(first.get(), second.get());

  // A different resolved typeface_id produces a distinct SkTypeface.
  sk_sp<SkTypeface> bold = skia_font_manager_->matchFamilyStyleCharacter(
      family_name.data(), bold_style, kBcp47Array, 1, 'A');
  ASSERT_TRUE(bold);
  EXPECT_NE(first.get(), bold.get());
}

TEST_P(FontDataManagerUnitTest, CountFamilies) {
  // The TestFontServiceApp returns a vector of 2 family names.
  EXPECT_EQ(skia_font_manager_->countFamilies(), 2);
}

TEST_P(FontDataManagerUnitTest, GetFamilyName) {
  SkString family_name;
  skia_font_manager_->getFamilyName(0, &family_name);
  EXPECT_EQ(family_name, SkString("First Font"));

  skia_font_manager_->getFamilyName(1, &family_name);
  EXPECT_EQ(family_name, SkString("Other Font"));

  SkString empty_family_name;

  // Asking for a negative index doesn't change the output parameter.
  skia_font_manager_->getFamilyName(-1, &empty_family_name);
  EXPECT_TRUE(empty_family_name.isEmpty());

  // There are only 2 font families, asking for index 2 doesn't change the
  // output parameter.
  skia_font_manager_->getFamilyName(2, &empty_family_name);
  EXPECT_TRUE(empty_family_name.isEmpty());
}

#if BUILDFLAG(IS_WIN)
TEST_F(FontDataManagerUnitTestBase, DisconnectHandler) {
  EXPECT_TRUE(skia_font_manager_->IsFontServiceConnected());

  test_font_data_service_app_.ClearReceivers();

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !skia_font_manager_->IsFontServiceConnected(); }));
}

TEST_F(FontDataManagerUnitTestBase, IsFontServiceConnectedSyncFailure) {
  EXPECT_TRUE(skia_font_manager_->IsFontServiceConnected());

  // A missing font while the Mojo service is still connected returns nullptr
  // over a successful sync IPC and must not mark the service disconnected.
  test_font_data_service_app_.set_unmatched_family("MissingFont");
  EXPECT_FALSE(
      skia_font_manager_->matchFamilyStyle("MissingFont", SkFontStyle()));
  EXPECT_TRUE(skia_font_manager_->IsFontServiceConnected());

  test_font_data_service_app_.ClearReceivers();
  // Attempting to match a font after the receiver closes fails the sync Mojo
  // IPC itself and must immediately mark the font service disconnected without
  // waiting for the disconnect task to be dispatched on the message loop.
  EXPECT_FALSE(
      skia_font_manager_->matchFamilyStyle("NonexistentFont", SkFontStyle()));
  EXPECT_FALSE(skia_font_manager_->IsFontServiceConnected());
}
#endif  // BUILDFLAG(IS_WIN)

INSTANTIATE_TEST_SUITE_P(All, FontDataManagerUnitTest, testing::Bool());

// Methods are unused in FontDataManager.
TEST_F(FontDataManagerDeathTest, CreateStyleSet) {
  EXPECT_DEATH_IF_SUPPORTED(skia_font_manager_->createStyleSet(0), "");
}

TEST_F(FontDataManagerDeathTest, MatchFamily) {
  EXPECT_DEATH_IF_SUPPORTED(skia_font_manager_->matchFamily("Segoe UI"), "");
}

}  // namespace

}  // namespace content
