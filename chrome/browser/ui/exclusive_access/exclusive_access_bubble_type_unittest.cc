// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/exclusive_access/exclusive_access_bubble_type.h"

#include <optional>
#include <string>

#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "components/fullscreen_control/fullscreen_features.h"
#include "components/strings/grit/components_strings.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace exclusive_access_bubble {

namespace {

// Keywords to identify strings for different types of ExclusiveAccessBubble.
constexpr char16_t kExitFullscreenString[] = u"exit full screen";
constexpr char16_t kPointerLockString[] = u"show your cursor";
constexpr char16_t kDownloadString[] = u"Download started";

class ExclusiveAccessBubbleTypeTest : public testing::Test {
 public:
  ExclusiveAccessBubbleTypeTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kFullscreenBubbleShowOrigin);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test GetBubbleText with an empty URL.
TEST_F(ExclusiveAccessBubbleTypeTest, GetBubbleTextEmptyURL) {
  std::u16string accelerator = u"Esc";
  bool has_download = false;
  bool notify_overridden = false;
  std::u16string actual_text = GetInstructionTextForType(
      EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION, accelerator,
      std::nullopt, has_download, notify_overridden);

  EXPECT_TRUE(actual_text.contains(accelerator));
  EXPECT_TRUE(actual_text.contains(kExitFullscreenString));
}

// Test GetBubbleText with a non-empty URL.
TEST_F(ExclusiveAccessBubbleTypeTest, GetBubbleTextNonEmptyURL) {
  std::u16string accelerator = u"Esc";
  url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  bool has_download = false;
  bool notify_overridden = false;
  std::u16string actual_text = GetInstructionTextForType(
      EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION, accelerator,
      std::make_optional<std::u16string>(base::UTF8ToUTF16(origin.Serialize())),
      has_download, notify_overridden);

  EXPECT_TRUE(actual_text.contains(accelerator));
  EXPECT_TRUE(actual_text.contains(u"example.com"));
  EXPECT_TRUE(actual_text.contains(kExitFullscreenString));
}

// Test GetBubbleText with a download and no override.
TEST_F(ExclusiveAccessBubbleTypeTest, GetBubbleTextWithDownloadNoOverride) {
  std::u16string accelerator = u"Esc";
  bool has_download = true;
  bool notify_overridden = false;
  std::u16string actual_text = GetInstructionTextForType(
      EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION, accelerator,
      std::nullopt, has_download, notify_overridden);

  EXPECT_TRUE(actual_text.contains(accelerator));
  EXPECT_TRUE(actual_text.contains(kDownloadString));
}

// Test GetInstructionTextForType for pointer lock exit instruction.
TEST_F(ExclusiveAccessBubbleTypeTest,
       GetInstructionTextForTypePointerLockExit) {
  std::u16string accelerator = u"Esc";
  url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  bool has_download = false;
  bool notify_overridden = false;
  std::u16string actual_text = GetInstructionTextForType(
      EXCLUSIVE_ACCESS_BUBBLE_TYPE_POINTERLOCK_EXIT_INSTRUCTION, accelerator,
      std::make_optional<std::u16string>(base::UTF8ToUTF16(origin.Serialize())),
      has_download, notify_overridden);

  EXPECT_TRUE(actual_text.contains(accelerator));
  EXPECT_TRUE(actual_text.contains(u"example.com"));
  EXPECT_TRUE(actual_text.contains(kPointerLockString));
}

// Test GetInstructionTextForType for keyboard lock exit instruction.
TEST_F(ExclusiveAccessBubbleTypeTest,
       GetInstructionTextForTypeKeyboardLockExit) {
  std::u16string accelerator = u"Esc";
  url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  bool has_download = false;
  bool notify_overridden = false;
  std::u16string actual_text = GetInstructionTextForType(
      EXCLUSIVE_ACCESS_BUBBLE_TYPE_KEYBOARD_LOCK_EXIT_INSTRUCTION, accelerator,
      std::make_optional<std::u16string>(base::UTF8ToUTF16(origin.Serialize())),
      has_download, notify_overridden);

  EXPECT_TRUE(actual_text.contains(accelerator));
  EXPECT_TRUE(actual_text.contains(u"example.com"));
  EXPECT_TRUE(actual_text.contains(kExitFullscreenString));
}

// Download notices name the origin only for tab fullscreen and keyboard lock,
// and keep the press or hold wording of the notice they replace.
TEST_F(ExclusiveAccessBubbleTypeTest, GetInstructionTextWithDownload) {
  static constexpr struct {
    ExclusiveAccessBubbleType type;
    bool names_origin;
    bool hold;
  } kTestCases[] = {
      {EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE, false, false},
      {EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION, true, false},
      {EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_POINTERLOCK_EXIT_INSTRUCTION,
       true, false},
      {EXCLUSIVE_ACCESS_BUBBLE_TYPE_POINTERLOCK_EXIT_INSTRUCTION, false, false},
      {EXCLUSIVE_ACCESS_BUBBLE_TYPE_KEYBOARD_LOCK_EXIT_INSTRUCTION, true, true},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message() << "type=" << test_case.type);
    EXPECT_EQ(test_case.names_origin,
              ShouldDisplayOrigin(test_case.type, /*has_download=*/true));
    EXPECT_EQ(test_case.type != EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE,
              ShouldDisplayOrigin(test_case.type, /*has_download=*/false));
    for (bool notify_overridden : {false, true}) {
      for (bool pass_origin : {false, true}) {
        SCOPED_TRACE(testing::Message()
                     << "notify_overridden=" << notify_overridden
                     << " pass_origin=" << pass_origin);
        const std::optional<std::u16string> origin =
            pass_origin ? std::optional<std::u16string>(u"example.com")
                        : std::nullopt;
        const bool names_origin = pass_origin && test_case.names_origin;

        const std::u16string text =
            GetInstructionTextForType(test_case.type, u"Esc", origin,
                                      /*has_download=*/true, notify_overridden);
        EXPECT_EQ(names_origin, text.contains(u"example.com"));
        EXPECT_EQ(test_case.hold, text.contains(u"press and hold |Esc|"));
        EXPECT_NE(test_case.hold, text.contains(u"press |Esc|"));
        EXPECT_NE(notify_overridden, text.contains(kDownloadString));

        const std::u16string touch_text = GetInstructionTextForTypeTouchBased(
            test_case.type, origin, /*has_download=*/true, notify_overridden);
        EXPECT_EQ(names_origin, touch_text.contains(u"example.com"));
        EXPECT_NE(notify_overridden, touch_text.contains(kDownloadString));
        EXPECT_EQ(notify_overridden, touch_text.contains(u"see download"));
      }
    }
  }

  // Browser and extension fullscreen have no site origin to name.
  for (ExclusiveAccessBubbleType type :
       {EXCLUSIVE_ACCESS_BUBBLE_TYPE_BROWSER_FULLSCREEN_EXIT_INSTRUCTION,
        EXCLUSIVE_ACCESS_BUBBLE_TYPE_EXTENSION_FULLSCREEN_EXIT_INSTRUCTION}) {
    SCOPED_TRACE(type);
    EXPECT_FALSE(ShouldDisplayOrigin(type, /*has_download=*/false));
    EXPECT_FALSE(ShouldDisplayOrigin(type, /*has_download=*/true));
    EXPECT_FALSE(GetInstructionTextForType(type, u"Esc", u"example.com",
                                           /*has_download=*/true,
                                           /*notify_overridden=*/false)
                     .contains(u"example.com"));
    EXPECT_FALSE(GetInstructionTextForTypeTouchBased(
                     type, u"example.com", /*has_download=*/true,
                     /*notify_overridden=*/false)
                     .contains(u"example.com"));
  }
}

}  // namespace

}  // namespace exclusive_access_bubble
