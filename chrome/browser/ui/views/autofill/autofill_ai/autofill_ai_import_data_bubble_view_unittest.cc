// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/autofill/autofill_ai/autofill_ai_import_data_bubble_view.h"

#include <optional>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/ui/autofill/autofill_ai/mock_autofill_ai_import_data_controller.h"
#include "chrome/browser/ui/views/autofill/payments/dialog_view_ids.h"
#include "chrome/grit/browser_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/autofill_ai_metrics.h"
#include "components/autofill/core/browser/payments/test_legal_message_line.h"
#include "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ui_base_types.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/link.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget_utils.h"

// TODO(crbug.com/362227379): Consider having an interactive UI test to evaluate
// both the controller and the view working together.
namespace autofill {

namespace {

using ::testing::AtLeast;
using ::testing::InSequence;
using ::testing::Mock;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::SizeIs;

// Returns the links of `label`. Only the first fragment of a (possibly wrapped)
// link is not ignored by accessibility, so only that fragment is returned.
std::vector<views::Link*> GetLinks(views::StyledLabel& label) {
  std::vector<views::Link*> links;
  for (views::View* child : label.children()) {
    if (auto* link = views::AsViewClass<views::Link>(child);
        link && !link->GetViewAccessibility().GetIsIgnored()) {
      links.push_back(link);
    }
  }
  return links;
}

class AutofillAiImportDataBubbleViewTest : public ChromeViewsTestBase {
 public:
  AutofillAiImportDataBubbleViewTest() = default;
  ~AutofillAiImportDataBubbleViewTest() override = default;

  // views::ViewsTestBase:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  }

  void CreateViewAndShow();

  void TearDown() override {
    ResetViewPointer();
    anchor_widget_.reset();
    ChromeViewsTestBase::TearDown();
  }

  AutofillAiImportDataBubbleView* view() { return view_.get(); }
  MockAutofillAiImportDataController& mock_controller() {
    return mock_controller_;
  }

  void ResetViewPointer() { view_ = nullptr; }

 private:
  content::RenderViewHostTestEnabler render_view_host_test_enabler_;
  TestingProfile profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<views::Widget> anchor_widget_;
  raw_ptr<AutofillAiImportDataBubbleView> view_ = nullptr;
  NiceMock<MockAutofillAiImportDataController> mock_controller_;
};

void AutofillAiImportDataBubbleViewTest::CreateViewAndShow() {
  // The bubble needs the parent as an anchor.
  views::Widget::InitParams params =
      CreateParams(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                   views::Widget::InitParams::TYPE_WINDOW);
  anchor_widget_ = std::make_unique<views::Widget>();
  anchor_widget_->Init(std::move(params));
  anchor_widget_->Show();
  std::vector<EntityAttributeUpdateDetails> details = {
      // The first two values are updates done by the user. Specifically
      // they updated their name and added country data.
      EntityAttributeUpdateDetails(
          /*attribute_name=*/u"Name", /*attribute_value=*/u"Jon doe",
          /*old_attribute_value=*/u"Seb doe",
          EntityAttributeUpdateType::kNewEntityAttributeUpdated),
      EntityAttributeUpdateDetails(
          /*attribute_name=*/u"Country", /*attribute_value=*/u"Brazil",
          /*old_attribute_value=*/u"Ukraine",
          EntityAttributeUpdateType::kNewEntityAttributeAdded),
      // The next two values are saying:
      // 1. That the user's passport expiry date information has not changed.
      // 2. That the user's passport issue date information has not changed.
      EntityAttributeUpdateDetails(
          /*attribute_name=*/u"Expiry date",
          /*attribute_value=*/u"12/12/2027",
          /*old_attribute_value=*/std::nullopt,
          EntityAttributeUpdateType::kNewEntityAttributeUnchanged),
      EntityAttributeUpdateDetails(
          /*attribute_name=*/u"Issue date",
          /*attribute_value=*/u"12/12/2020",
          /*old_attribute_value=*/std::nullopt,
          EntityAttributeUpdateType::kNewEntityAttributeUnchanged)};
  ON_CALL(mock_controller(), GetUpdatedAttributesDetails())
      .WillByDefault(Return(details));
  ON_CALL(mock_controller(), CloseOnAccept()).WillByDefault(Return(true));
  ON_CALL(mock_controller(), GetNoticeStringId())
      .WillByDefault(Return(IDS_AUTOFILL_AI_SAVE_ENTITY_DIALOG_SUBTITLE));

  auto view_unique = std::make_unique<AutofillAiImportDataBubbleView>(
      views::BubbleAnchor(anchor_widget_->GetContentsView()),
      web_contents_.get(), &mock_controller_);
  view_ = view_unique.get();
  views::BubbleDialogDelegateView::CreateBubble(std::move(view_unique))->Show();
}

TEST_F(AutofillAiImportDataBubbleViewTest, HasCloseButton) {
  CreateViewAndShow();
  EXPECT_TRUE(view()->ShouldShowCloseButton());
}

TEST_F(AutofillAiImportDataBubbleViewTest, AcceptInvokesTheController) {
  CreateViewAndShow();

  base::RunLoop run_loop;
  EXPECT_CALL(mock_controller(), OnSaveButtonClicked);
  EXPECT_CALL(mock_controller(), OnBubbleClosed).WillOnce([this, &run_loop]() {
    ResetViewPointer();
    run_loop.Quit();
  });

  view()->AcceptDialog();
  run_loop.Run();
}

// Tests that the bubble is not closed when the controller does not want to
// close it on accept.
TEST_F(AutofillAiImportDataBubbleViewTest, AcceptDoesNotCloseTheBubble) {
  CreateViewAndShow();
  EXPECT_CALL(mock_controller(), CloseOnAccept()).WillOnce(Return(false));
  EXPECT_CALL(mock_controller(), OnSaveButtonClicked);
  EXPECT_CALL(mock_controller(), OnBubbleClosed).Times(0);
  view()->AcceptDialog();

  task_environment()->RunUntilIdle();
  // Clear expectations explicitly since the widget is destroyed during tear
  // down.
  Mock::VerifyAndClearExpectations(&mock_controller());
}

TEST_F(AutofillAiImportDataBubbleViewTest, AcceptShowsThrobber) {
  CreateViewAndShow();
  EXPECT_CALL(mock_controller(), CloseOnAccept()).WillOnce(Return(false));
  EXPECT_CALL(mock_controller(), OnSaveButtonClicked);

  views::View* throbber = view()->GetViewByID(DialogViewId::LOADING_THROBBER);
  ASSERT_TRUE(throbber);
  EXPECT_FALSE(throbber->parent()->GetVisible());

  view()->AcceptDialog();

  EXPECT_TRUE(throbber->parent()->GetVisible());
  EXPECT_EQ(view()->buttons(),
            static_cast<int>(ui::mojom::DialogButton::kNone));
}

TEST_F(AutofillAiImportDataBubbleViewTest, CancelInvokesTheController) {
  CreateViewAndShow();

  base::RunLoop run_loop;
  EXPECT_CALL(mock_controller(), OnBubbleClosed).WillOnce([this, &run_loop]() {
    ResetViewPointer();
    run_loop.Quit();
  });

  view()->CancelDialog();
  run_loop.Run();
}

TEST_F(AutofillAiImportDataBubbleViewTest,
       WalletIconShownWhenBrandingDisabledForSavePrompt) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillAiWalletPassBranding2026);
  EXPECT_CALL(mock_controller(), IsWalletableEntity())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(mock_controller(), IsSavePrompt()).WillRepeatedly(Return(true));
  EXPECT_CALL(mock_controller(), GetSaveUpdateDialogTitleImagesResourceId())
      .WillRepeatedly(Return(IDR_AUTOFILL_SAVE_DRIVERS_LICENSE_LOTTIE));
  EXPECT_CALL(mock_controller(), GetNoticeStringId())
      .WillRepeatedly(
          Return(IDS_AUTOFILL_AI_SAVE_ENTITY_TO_WALLET_DIALOG_SUBTITLE_NEW));
  CreateViewAndShow();

  ASSERT_NE(view()->GetBubbleFrameView()->title(), nullptr);
  auto* title_view = views::AsViewClass<views::BoxLayoutView>(
      view()->GetBubbleFrameView()->title());
  ASSERT_NE(title_view, nullptr);
  EXPECT_EQ(title_view->children().size(), 2u);
  EXPECT_EQ(title_view->GetCrossAxisAlignment(),
            views::BoxLayout::CrossAxisAlignment::kCenter);
  EXPECT_EQ(title_view->children()[1]->GetProperty(views::kMarginsKey),
            nullptr);
}

TEST_F(AutofillAiImportDataBubbleViewTest,
       WalletIconNotShownWhenBrandingEnabledForSavePrompt) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAutofillAiWalletPassBranding2026);
  EXPECT_CALL(mock_controller(), IsWalletableEntity())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(mock_controller(), IsSavePrompt()).WillRepeatedly(Return(true));
  EXPECT_CALL(mock_controller(), IsBranding2026FeatureEnabled())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(mock_controller(), GetSaveUpdateDialogTitleImagesResourceId())
      .WillRepeatedly(Return(IDR_AUTOFILL_SAVE_DRIVERS_LICENSE_LOTTIE));
  EXPECT_CALL(mock_controller(), GetNoticeStringId())
      .WillRepeatedly(
          Return(IDS_AUTOFILL_AI_SAVE_ENTITY_TO_WALLET_DIALOG_SUBTITLE_NEW));
  CreateViewAndShow();

  ASSERT_NE(view()->GetBubbleFrameView()->title(), nullptr);
  views::View* title_view = view()->GetBubbleFrameView()->title();
  EXPECT_EQ(title_view->children().size(), 0u);
}

TEST_F(AutofillAiImportDataBubbleViewTest,
       WalletIconShownWhenBrandingEnabledForVehicleSavePrompt) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAutofillAiWalletPassBranding2026);
  EntityInstance vehicle_entity = test::GetVehicleEntityInstance(
      {.record_type = EntityInstance::RecordType::kServerWallet});
  EXPECT_CALL(mock_controller(), IsWalletableEntity())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(mock_controller(), IsSavePrompt()).WillRepeatedly(Return(true));
  EXPECT_CALL(mock_controller(), IsBranding2026FeatureEnabled())
      .WillRepeatedly(Return(false));
  EXPECT_CALL(mock_controller(), GetAutofillAiData())
      .WillRepeatedly(Return(vehicle_entity));
  EXPECT_CALL(mock_controller(), GetSaveUpdateDialogTitleImagesResourceId())
      .WillRepeatedly(Return(IDR_AUTOFILL_SAVE_VEHICLE_LOTTIE));
  EXPECT_CALL(mock_controller(), GetNoticeStringId())
      .WillRepeatedly(
          Return(IDS_AUTOFILL_AI_SAVE_ENTITY_TO_WALLET_DIALOG_SUBTITLE_NEW));
  CreateViewAndShow();

  ASSERT_NE(view()->GetBubbleFrameView()->title(), nullptr);
  views::BoxLayoutView* title_view = views::AsViewClass<views::BoxLayoutView>(
      view()->GetBubbleFrameView()->title());
  ASSERT_NE(title_view, nullptr);
  EXPECT_EQ(title_view->children().size(), 2u);
  EXPECT_EQ(title_view->GetCrossAxisAlignment(),
            views::BoxLayout::CrossAxisAlignment::kCenter);
}

TEST_F(AutofillAiImportDataBubbleViewTest,
       WalletIconShownWhenBrandingEnabledForUpdatePrompt) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillAiWalletPassBranding2026,
                            features::kAutofillEnableGradientGoogleLogos},
      /*disabled_features=*/{});
  EXPECT_CALL(mock_controller(), IsWalletableEntity())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(mock_controller(), IsSavePrompt()).WillRepeatedly(Return(false));
  EXPECT_CALL(mock_controller(), IsBranding2026FeatureEnabled())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(mock_controller(), GetNoticeStringId())
      .WillRepeatedly(
          Return(IDS_AUTOFILL_AI_UPDATE_ENTITY_TO_WALLET_DIALOG_SUBTITLE));
  CreateViewAndShow();

  ASSERT_NE(view()->GetBubbleFrameView()->title(), nullptr);
  views::BoxLayoutView* title_view = views::AsViewClass<views::BoxLayoutView>(
      view()->GetBubbleFrameView()->title());
  ASSERT_NE(title_view, nullptr);
  EXPECT_EQ(title_view->children().size(), 2u);
  EXPECT_EQ(title_view->GetCrossAxisAlignment(),
            views::BoxLayout::CrossAxisAlignment::kStart);

  gfx::Insets* margins =
      title_view->children()[1]->GetProperty(views::kMarginsKey);
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // The gradient Wallet icon is 24x24, matching the title label's line height,
  // so no top margin is added to vertically center it.
  EXPECT_EQ(margins, nullptr);
#else
  // Non-branded builds use a 20x20 placeholder vector icon, so a top margin is
  // added to vertically center it against the first line of the title label.
  ASSERT_NE(margins, nullptr);
  EXPECT_GT(margins->top(), 0);
  EXPECT_EQ(margins->left(), 0);
  EXPECT_EQ(margins->bottom(), 0);
  EXPECT_EQ(margins->right(), 0);
#endif
}

TEST_F(
    AutofillAiImportDataBubbleViewTest,
    WalletIconShownWhenBrandingEnabledForUpdatePrompt_GradientGoogleLogosDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillAiWalletPassBranding2026},
      /*disabled_features=*/{features::kAutofillEnableGradientGoogleLogos});
  EXPECT_CALL(mock_controller(), IsWalletableEntity())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(mock_controller(), IsSavePrompt()).WillRepeatedly(Return(false));
  EXPECT_CALL(mock_controller(), IsBranding2026FeatureEnabled())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(mock_controller(), GetNoticeStringId())
      .WillRepeatedly(
          Return(IDS_AUTOFILL_AI_UPDATE_ENTITY_TO_WALLET_DIALOG_SUBTITLE));
  CreateViewAndShow();

  ASSERT_NE(view()->GetBubbleFrameView()->title(), nullptr);
  views::BoxLayoutView* title_view = views::AsViewClass<views::BoxLayoutView>(
      view()->GetBubbleFrameView()->title());
  ASSERT_NE(title_view, nullptr);
  EXPECT_EQ(title_view->children().size(), 2u);
  EXPECT_EQ(title_view->GetCrossAxisAlignment(),
            views::BoxLayout::CrossAxisAlignment::kStart);

  gfx::Insets* margins =
      title_view->children()[1]->GetProperty(views::kMarginsKey);
  ASSERT_NE(margins, nullptr);
  EXPECT_GT(margins->top(), 0);
  EXPECT_EQ(margins->left(), 0);
  EXPECT_EQ(margins->bottom(), 0);
  EXPECT_EQ(margins->right(), 0);
}

TEST_F(AutofillAiImportDataBubbleViewTest,
       WalletPassDisclosureShownWhenLegalMessageLinesNotEmpty) {
  base::HistogramTester histogram_tester;
  LegalMessageLines legal_message_lines = {
      TestLegalMessageLine("Test legal message")};
  EXPECT_CALL(mock_controller(), GetLegalMessageLines())
      .WillRepeatedly(testing::ReturnRef(legal_message_lines));
  CreateViewAndShow();

  EXPECT_NE(view()->GetViewByID(DialogViewId::LEGAL_MESSAGE_VIEW), nullptr);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Ai.WalletNotice.Save.Funnel",
      AutofillAiWalletNoticeFunnelEvents::kLegalMessageShown, 1);
}

TEST_F(AutofillAiImportDataBubbleViewTest,
       WalletPassDisclosureNotShownWhenLegalMessageLinesEmpty) {
  base::HistogramTester histogram_tester;
  LegalMessageLines legal_message_lines;
  EXPECT_CALL(mock_controller(), GetLegalMessageLines())
      .WillRepeatedly(testing::ReturnRef(legal_message_lines));
  CreateViewAndShow();

  EXPECT_EQ(view()->GetViewByID(DialogViewId::LEGAL_MESSAGE_VIEW), nullptr);
  histogram_tester.ExpectTotalCount("Autofill.Ai.WalletNotice.Save.Funnel", 0);
}

// Tests that the private pass notice links to the private pass help center and
// that the link to the Privacy Policy is shown in a separate paragraph below.
TEST_F(AutofillAiImportDataBubbleViewTest, PrivatePassNoticeLinks) {
  EXPECT_CALL(mock_controller(), IsWalletableEntity())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(mock_controller(), GetNoticeStringId())
      .WillRepeatedly(Return(
          IDS_AUTOFILL_AI_SAVE_ENTITY_TO_WALLET_DIALOG_SUBTITLE_PRIVATE_PASS));
  CreateViewAndShow();
  views::test::RunScheduledLayout(view()->GetWidget());

  // The subtitle container is the first child of the main content wrapper.
  views::View* subtitle_container = view()->children()[0]->children()[0];
  ASSERT_THAT(subtitle_container->children(), SizeIs(2));
  auto* notice =
      views::AsViewClass<views::StyledLabel>(subtitle_container->children()[0]);
  auto* privacy_policy =
      views::AsViewClass<views::StyledLabel>(subtitle_container->children()[1]);
  ASSERT_TRUE(notice);
  ASSERT_TRUE(privacy_policy);
  EXPECT_LT(notice->bounds().bottom(), privacy_policy->bounds().y());

  std::vector<views::Link*> notice_links = GetLinks(*notice);
  ASSERT_THAT(notice_links, SizeIs(1));
  EXPECT_EQ(notice_links[0]->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(
                IDS_AUTOFILL_HOW_THIS_INFO_IS_USED_ACROSS_GOOGLE_LINK));
  std::vector<views::Link*> privacy_policy_links = GetLinks(*privacy_policy);
  ASSERT_THAT(privacy_policy_links, SizeIs(1));
  EXPECT_EQ(privacy_policy_links[0]->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_AUTOFILL_PRIVACY_POLICY_LINK));

  {
    InSequence s;
    EXPECT_CALL(mock_controller(), OnGoToWalletLinkClicked);
    EXPECT_CALL(mock_controller(), OnPrivacyPolicyLinkClicked);
  }
  const ui::KeyEvent space_pressed(ui::EventType::kKeyPressed, ui::VKEY_SPACE,
                                   ui::EF_NONE);
  notice_links[0]->OnKeyPressed(space_pressed);
  privacy_policy_links[0]->OnKeyPressed(space_pressed);
}

// Tests that no Privacy Policy paragraph is shown for other Wallet notices.
TEST_F(AutofillAiImportDataBubbleViewTest, NoPrivacyPolicyLinkForOtherNotices) {
  EXPECT_CALL(mock_controller(), IsWalletableEntity())
      .WillRepeatedly(Return(true));
  EXPECT_CALL(mock_controller(), IsSavePrompt()).WillRepeatedly(Return(true));
  EXPECT_CALL(mock_controller(), GetSaveUpdateDialogTitleImagesResourceId())
      .WillRepeatedly(Return(IDR_AUTOFILL_SAVE_VEHICLE_LOTTIE));
  EXPECT_CALL(mock_controller(), GetNoticeStringId())
      .WillRepeatedly(
          Return(IDS_AUTOFILL_AI_SAVE_ENTITY_TO_WALLET_DIALOG_SUBTITLE_NEW));
  CreateViewAndShow();

  // The subtitle container is the first child of the main content wrapper.
  EXPECT_THAT(view()->children()[0]->children()[0]->children(), SizeIs(1));
}

// Tests that both the accept and cancel buttons are styled as `kTonal` when
// `MustShowEquallyWeightedButtons()` returns `true`.
TEST_F(AutofillAiImportDataBubbleViewTest,
       EquallyWeightedButtonsShownWhenControllerReturnsTrue) {
  EXPECT_CALL(mock_controller(), MustShowEquallyWeightedButtons())
      .Times(AtLeast(1))
      .WillRepeatedly(Return(true));
  CreateViewAndShow();

  EXPECT_EQ(view()->GetDefaultDialogButton(),
            static_cast<int>(ui::mojom::DialogButton::kOk));
  EXPECT_EQ(view()->GetDialogButtonStyle(ui::mojom::DialogButton::kOk),
            ui::ButtonStyle::kTonal);
  EXPECT_EQ(view()->GetDialogButtonStyle(ui::mojom::DialogButton::kCancel),
            ui::ButtonStyle::kTonal);
  ASSERT_NE(view()->GetOkButton(), nullptr);
  ASSERT_NE(view()->GetCancelButton(), nullptr);
  EXPECT_EQ(view()->GetOkButton()->GetStyle(), ui::ButtonStyle::kTonal);
  EXPECT_EQ(view()->GetCancelButton()->GetStyle(), ui::ButtonStyle::kTonal);
}

// Tests that only the accept button is styled as `kProminent` and the cancel
// button is styled as `kTonal` when `MustShowEquallyWeightedButtons()`
// returns `false`.
TEST_F(AutofillAiImportDataBubbleViewTest,
       EquallyWeightedButtonsNotShownWhenControllerReturnsFalse) {
  EXPECT_CALL(mock_controller(), MustShowEquallyWeightedButtons())
      .Times(AtLeast(1))
      .WillRepeatedly(Return(false));
  CreateViewAndShow();

  EXPECT_EQ(view()->GetDefaultDialogButton(),
            static_cast<int>(ui::mojom::DialogButton::kOk));
  EXPECT_EQ(view()->GetDialogButtonStyle(ui::mojom::DialogButton::kOk),
            ui::ButtonStyle::kProminent);
  EXPECT_EQ(view()->GetDialogButtonStyle(ui::mojom::DialogButton::kCancel),
            ui::ButtonStyle::kTonal);
  ASSERT_NE(view()->GetOkButton(), nullptr);
  ASSERT_NE(view()->GetCancelButton(), nullptr);
  EXPECT_EQ(view()->GetOkButton()->GetStyle(), ui::ButtonStyle::kProminent);
  EXPECT_EQ(view()->GetCancelButton()->GetStyle(), ui::ButtonStyle::kTonal);
}

}  // namespace

}  // namespace autofill
