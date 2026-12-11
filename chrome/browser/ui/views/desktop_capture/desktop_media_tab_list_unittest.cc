// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/desktop_capture/desktop_media_tab_list.h"

#include <memory>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/data_protection/data_protection_features.h"
#include "chrome/browser/media/webrtc/desktop_media_list.h"
#include "chrome/browser/media/webrtc/fake_desktop_media_list.h"
#include "chrome/browser/ui/views/desktop_capture/desktop_media_picker_views.h"
#include "chrome/browser/ui/views/desktop_capture/desktop_media_picker_views_test_api.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/views/chrome_test_views_delegate.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/desktop_media_id.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/views/controls/table/table_view.h"
#include "ui/views/test/views_test_helper.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"

using testing::Return;
using testing::ReturnRef;

const content::DesktopMediaID kDesktopMediaID0(
    content::DesktopMediaID::Type::TYPE_WEB_CONTENTS,
    0);
const content::DesktopMediaID kDesktopMediaID1(
    content::DesktopMediaID::Type::TYPE_WEB_CONTENTS,
    1);
constexpr char16_t kSourceName0[] = u"source_0";
constexpr char16_t kSourceName1[] = u"source_1";
const int kMaxPreviewTitleLength = 500;

class DesktopMediaTabListTest : public testing::Test {
 public:
  DesktopMediaTabListTest() {
    picker_views_ = std::make_unique<DesktopMediaPickerImpl>();

    const std::u16string kAppName = u"foo";
    DesktopMediaPicker::Params picker_params{
        DesktopMediaPicker::Params::RequestSource::kUnknown};
    picker_params.context = test_helper_->GetContext();
    picker_params.app_name = kAppName;
    picker_params.target_name = kAppName;
    picker_params.request_audio = true;

    std::vector<std::unique_ptr<DesktopMediaList>> source_lists;
    source_lists.push_back(std::make_unique<FakeDesktopMediaList>(
        DesktopMediaList::Type::kWebContents));
    media_list_ = static_cast<FakeDesktopMediaList*>(source_lists.back().get());

    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         "DesktopMediaPickerDialogView");

    picker_views_->Show(picker_params, std::move(source_lists),
                        base::DoNothing());
    test_api_.set_picker(picker_views_.get());

    tab_list_ =
        static_cast<DesktopMediaTabList*>(test_api_.GetSelectedListView());
    list_ = tab_list_->table_;
    preview_ = tab_list_->preview_;
    preview_label_ = tab_list_->preview_label_;
    empty_preview_label_ = tab_list_->empty_preview_label_;

    widget_destroyed_waiter_ =
        std::make_unique<views::test::WidgetDestroyedWaiter>(
            waiter.WaitIfNeededAndGet());

    SkBitmap bitmap0;
    bitmap0.allocN32Pixels(16, 14);
    bitmap0.eraseColor(SK_ColorYELLOW);
    preview_0_ = gfx::ImageSkia::CreateFrom1xBitmap(bitmap0);
    media_list_->AddSourceByFullMediaID(kDesktopMediaID0);
    media_list_->SetSourceName(0, kSourceName0);
    media_list_->SetSourcePreview(0, preview_0_);

    SkBitmap bitmap1;
    bitmap1.allocN32Pixels(16, 14);
    bitmap1.eraseColor(SK_ColorRED);
    preview_1_ = gfx::ImageSkia::CreateFrom1xBitmap(bitmap1);
    media_list_->AddSourceByFullMediaID(kDesktopMediaID1);
    media_list_->SetSourceName(1, kSourceName1);
    media_list_->SetSourcePreview(1, preview_1_);
  }

  ~DesktopMediaTabListTest() override = default;

  void TearDown() override {
    empty_preview_label_ = nullptr;
    if (GetPickerDialogView()) {
      GetPickerDialogView()->GetWidget()->CloseNow();
    }
    widget_destroyed_waiter_->Wait();
  }

  DesktopMediaPickerDialogView* GetPickerDialogView() const {
    return picker_views_->GetDialogViewForTesting();
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<views::ViewsTestHelper> test_helper_ =
      views::ViewsTestHelper::Create(
          std::make_unique<ChromeTestViewsDelegate<>>());
  raw_ptr<FakeDesktopMediaList, DanglingUntriaged> media_list_;
  std::unique_ptr<DesktopMediaPickerImpl> picker_views_;
  DesktopMediaPickerViewsTestApi test_api_;
  raw_ptr<DesktopMediaTabList, DanglingUntriaged> tab_list_;
  raw_ptr<views::ImageView, DanglingUntriaged> preview_;
  raw_ptr<views::TableView, DanglingUntriaged> list_;
  raw_ptr<views::Label, DanglingUntriaged> preview_label_;
  raw_ptr<views::Label> empty_preview_label_ = nullptr;
  std::unique_ptr<views::test::WidgetDestroyedWaiter> widget_destroyed_waiter_;

  gfx::ImageSkia preview_0_;
  gfx::ImageSkia preview_1_;
};

TEST_F(DesktopMediaTabListTest, InitialSelection) {
  EXPECT_TRUE(preview_label_->GetText().empty());

  test_api_.PressMouseOnSourceAtIndex(0);

  EXPECT_EQ(preview_label_->GetText(), kSourceName0);
}

TEST_F(DesktopMediaTabListTest, TitleUpdatedIfTitleOfSelectedTabChanges) {
  test_api_.PressMouseOnSourceAtIndex(0);

  ASSERT_EQ(preview_label_->GetText(), kSourceName0);

  std::u16string new_name = u"new_name";
  media_list_->SetSourceName(0, new_name);

  // Label should have been updated.
  EXPECT_EQ(preview_label_->GetText(), new_name);
}

TEST_F(DesktopMediaTabListTest, SelectedSourceHasPreview) {
  test_api_.PressMouseOnSourceAtIndex(0);

  EXPECT_TRUE(preview_->GetImage().BackedBySameObjectAs(preview_0_));
}

TEST_F(DesktopMediaTabListTest, UpdatedPreview) {
  test_api_.PressMouseOnSourceAtIndex(0);

  SkBitmap bitmap_blue;
  bitmap_blue.allocN32Pixels(16, 14);
  bitmap_blue.eraseColor(SK_ColorBLUE);
  gfx::ImageSkia new_preview = gfx::ImageSkia::CreateFrom1xBitmap(bitmap_blue);

  EXPECT_FALSE(preview_->GetImage().BackedBySameObjectAs(new_preview));

  media_list_->SetSourcePreview(0, new_preview);

  EXPECT_TRUE(preview_->GetImage().BackedBySameObjectAs(new_preview));
}

TEST_F(DesktopMediaTabListTest, IgnorePreviewUpdatesForUnselectedSource) {
  test_api_.PressMouseOnSourceAtIndex(0);

  // Let the tab list know that the non-selected source #1 has a new preview.
  media_list_->SetSourcePreview(1, gfx::ImageSkia());

  // Preview image is unchanged.
  EXPECT_TRUE(preview_->GetImage().BackedBySameObjectAs(preview_0_));
}

TEST_F(DesktopMediaTabListTest, PreviewedSourceChange) {
  test_api_.PressMouseOnSourceAtIndex(0);

  EXPECT_TRUE(preview_->GetImage().BackedBySameObjectAs(preview_0_));

  test_api_.PressMouseOnSourceAtIndex(1);

  EXPECT_FALSE(preview_->GetImage().BackedBySameObjectAs(preview_0_));
  EXPECT_TRUE(preview_->GetImage().BackedBySameObjectAs(preview_1_));
}

TEST_F(DesktopMediaTabListTest, LongPageTitle) {
  std::u16string long_title(kMaxPreviewTitleLength + 1, 'a');
  media_list_->SetSourceName(0, long_title);

  std::u16string short_title(kMaxPreviewTitleLength, 'a');

  // Select source #0 now that it has a long title.
  test_api_.PressMouseOnSourceAtIndex(0);

  EXPECT_EQ(preview_label_->GetText(), short_title);

  // Also fire an OnSourceNameChanged event for the selected source #0.
  media_list_->SetSourceName(0, long_title);

  EXPECT_EQ(preview_label_->GetText(), short_title);
}

TEST_F(DesktopMediaTabListTest, RemoveSelectedSourceClearsSelectionAndPreview) {
  test_api_.PressMouseOnSourceAtIndex(0);
  ASSERT_EQ(tab_list_->GetSelection(), kDesktopMediaID0);
  ASSERT_TRUE(preview_->GetVisible());
  ASSERT_FALSE(empty_preview_label_->GetVisible());
  ASSERT_EQ(preview_label_->GetText(), kSourceName0);
  ASSERT_TRUE(GetPickerDialogView()->IsDialogButtonEnabled(
      ui::mojom::DialogButton::kOk));

  media_list_->RemoveSource(0);

  EXPECT_EQ(tab_list_->GetSelection(), std::nullopt);
  EXPECT_FALSE(preview_->GetVisible());
  EXPECT_TRUE(empty_preview_label_->GetVisible());
  EXPECT_TRUE(preview_label_->GetText().empty());
  EXPECT_FALSE(GetPickerDialogView()->IsDialogButtonEnabled(
      ui::mojom::DialogButton::kOk));
}

TEST_F(DesktopMediaTabListTest,
       RemoveUnselectedSourcePreservesSelectionAndPreview) {
  test_api_.PressMouseOnSourceAtIndex(1);
  ASSERT_EQ(tab_list_->GetSelection(), kDesktopMediaID1);
  ASSERT_TRUE(preview_->GetVisible());
  ASSERT_TRUE(preview_->GetImage().BackedBySameObjectAs(preview_1_));
  ASSERT_EQ(preview_label_->GetText(), kSourceName1);
  ASSERT_TRUE(GetPickerDialogView()->IsDialogButtonEnabled(
      ui::mojom::DialogButton::kOk));

  media_list_->RemoveSource(0);

  EXPECT_EQ(tab_list_->GetSelection(), kDesktopMediaID1);
  EXPECT_TRUE(preview_->GetVisible());
  EXPECT_TRUE(preview_->GetImage().BackedBySameObjectAs(preview_1_));
  EXPECT_EQ(preview_label_->GetText(), kSourceName1);
  EXPECT_TRUE(GetPickerDialogView()->IsDialogButtonEnabled(
      ui::mojom::DialogButton::kOk));
}

#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
class DesktopMediaTabListProtectionTest : public DesktopMediaTabListTest {
 public:
  DesktopMediaTabListProtectionTest() {
    feature_list_.InitAndEnableFeature(
        enterprise_data_protection::kEnableTabSharingProtection);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(DesktopMediaTabListProtectionTest, BlockedSourceIconTooltipAndAXName) {
  content::DesktopMediaID blocked_id(
      content::DesktopMediaID::Type::TYPE_WEB_CONTENTS, 2);
  media_list_->AddSourceByFullMediaID(blocked_id);
  media_list_->SetSourceName(2, u"blocked_source");
  media_list_->SetSourceSharingBlocked(2, true);
  media_list_->SetSourceThumbnail(0);
  media_list_->SetSourceThumbnail(2);

  EXPECT_TRUE(list_->model()->GetIcon(0).IsImage());
  EXPECT_FALSE(list_->model()->GetIcon(0).IsVectorIcon());
  EXPECT_TRUE(list_->model()->GetIcon(2).IsVectorIcon());

  EXPECT_TRUE(list_->model()->GetTooltip(0).empty());

  const std::u16string blocked_tooltip =
      l10n_util::GetStringUTF16(IDS_POLICY_DLP_SCREEN_SHARE_BLOCKED_TITLE);
  EXPECT_EQ(list_->model()->GetTooltip(2), blocked_tooltip);
  EXPECT_NE(list_->model()->GetAXNameForRow(2, {0}).find(blocked_tooltip),
            std::u16string::npos);
}

TEST_F(DesktopMediaTabListProtectionTest, BlockedSourcePreviewMessage) {
  content::DesktopMediaID blocked_id(
      content::DesktopMediaID::Type::TYPE_WEB_CONTENTS, 2);
  media_list_->AddSourceByFullMediaID(blocked_id);
  media_list_->SetSourceName(2, u"blocked_source");
  media_list_->SetSourceSharingBlocked(2, true);

  // Initially empty preview label has default text.
  EXPECT_EQ(empty_preview_label_->GetText(),
            l10n_util::GetStringUTF16(IDS_DESKTOP_MEDIA_PICKER_EMPTY_PREVIEW));

  // Select the blocked source.
  test_api_.PressMouseOnSourceAtIndex(2);

  // Preview should be hidden, and empty preview label visible with blocked
  // message.
  EXPECT_FALSE(preview_->GetVisible());
  EXPECT_TRUE(empty_preview_label_->GetVisible());
  EXPECT_EQ(
      empty_preview_label_->GetText(),
      l10n_util::GetStringUTF16(IDS_DESKTOP_MEDIA_PICKER_BLOCKED_PREVIEW));

  // Clearing selection restores the default empty preview message.
  tab_list_->ClearSelection();
  EXPECT_TRUE(empty_preview_label_->GetVisible());
  EXPECT_EQ(empty_preview_label_->GetText(),
            l10n_util::GetStringUTF16(IDS_DESKTOP_MEDIA_PICKER_EMPTY_PREVIEW));
}
#endif  // BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
