// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/send_tab_to_self/send_tab_to_self_no_target_device_bubble_view.h"

#include <memory>
#include <string>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"

namespace send_tab_to_self {

class SendTabToSelfNoTargetDeviceBubbleViewTest : public ChromeViewsTestBase {
 protected:
  void SetUp() override {
    TestingProfile::Builder builder;
    builder.AddTestingFactories(
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
                {TestingProfile::TestingFactory{
                    ChromeSigninClientFactory::GetInstance(),
                    base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                        &test_url_loader_factory_)}}));
    profile_ = builder.Build();

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());
    identity_test_env()->SetTestURLLoaderFactory(&test_url_loader_factory_);

    ChromeViewsTestBase::SetUp();

    // Create an anchor for the widget.
    anchor_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                         views::Widget::InitParams::TYPE_WINDOW);

    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
  }

  void CreateNoTargetDeviceBubble() {
    auto* bubble = new SendTabToSelfNoTargetDeviceBubbleView(
        views::BubbleAnchor(anchor_widget_->GetContentsView()),
        web_contents_.get());
    bubble_widget_ = views::BubbleDialogDelegateView::CreateBubble(bubble);
    bubble_ = bubble;
  }

  void TearDown() override {
    bubble_ = nullptr;
    views::Widget* widget = bubble_widget_;
    bubble_widget_ = nullptr;
    widget->CloseNow();
    anchor_widget_.reset();
    web_contents_.reset();
    ChromeViewsTestBase::TearDown();
    identity_test_env_adaptor_.reset();
    profile_.reset();
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

  // Recursively searches for a views::Label child with the matching text.
  views::Label* FindLabelWithText(const std::u16string& text) {
    return FindLabelWithTextRecursively(bubble_, text);
  }

  views::Label* FindLabelWithTextRecursively(views::View* view,
                                             const std::u16string& text) {
    if (auto* label = views::AsViewClass<views::Label>(view)) {
      if (label->GetText() == text) {
        return label;
      }
    }
    for (views::View* child : view->children()) {
      if (auto* result = FindLabelWithTextRecursively(child, text)) {
        return result;
      }
    }
    return nullptr;
  }

  std::unique_ptr<TestingProfile> profile_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  content::RenderViewHostTestEnabler test_render_host_factories_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<views::Widget> anchor_widget_;
  raw_ptr<SendTabToSelfNoTargetDeviceBubbleView> bubble_ = nullptr;
  raw_ptr<views::Widget> bubble_widget_ = nullptr;
};

// Verifies that the "no target devices" layout renders when the user is signed
// in without other active devices, falling back to the placeholder avatar
// hidden from accessibility when no account avatar image has been fetched yet.
TEST_F(SendTabToSelfNoTargetDeviceBubbleViewTest, LoadsDeviceActivityDesign) {
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@host.com", signin::ConsentLevel::kSignin);

  CreateNoTargetDeviceBubble();

  // Window title and close button should be configured on the bubble.
  EXPECT_EQ(bubble_->GetWindowTitle(),
            l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF));
  EXPECT_TRUE(bubble_->ShouldShowCloseButton());

  // Ok button should not be visible.
  EXPECT_FALSE(bubble_->GetOkButton());

  // Verify labels contain the correct "no devices" notice and account email.
  EXPECT_NE(nullptr, FindLabelWithText(l10n_util::GetStringUTF16(
                         IDS_SEND_TAB_TO_SELF_NO_TARGET_DEVICE_LABEL)));
  views::Label* email_label = FindLabelWithText(u"user@host.com");
  ASSERT_NE(nullptr, email_label);

  // Verify the account info row contains both the avatar image and email label.
  ASSERT_NE(nullptr, email_label->parent());
  ASSERT_EQ(2u, email_label->parent()->children().size());
  auto* avatar_view = views::AsViewClass<views::ImageView>(
      email_label->parent()->children()[0]);
  ASSERT_NE(nullptr, avatar_view);
  EXPECT_FALSE(avatar_view->GetImageModel().IsEmpty());
  EXPECT_EQ(gfx::Size(24, 24), avatar_view->GetImageModel().Size());

  // The avatar image is decorative next to the account email and should be
  // hidden from accessibility.
  ui::AXNodeData node_data;
  avatar_view->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_TRUE(node_data.HasState(ax::mojom::State::kInvisible));

  // Frame view should not have a header view.
  EXPECT_EQ(nullptr, bubble_->GetBubbleFrameView()->GetHeaderViewForTesting());
}

// Verifies that when the primary account has a fetched avatar image, the bubble
// renders that image resized to 24x24 rather than the placeholder icon and
// keeps it invisible to accessibility.
TEST_F(SendTabToSelfNoTargetDeviceBubbleViewTest, UsesFetchedAccountAvatar) {
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user@host.com", signin::ConsentLevel::kSignin);
  identity_test_env()->SimulateSuccessfulFetchOfAccountInfo(
      account_info.GetAccountId(), account_info.GetEmail(),
      account_info.GetGaiaId(), /*hosted_domain=*/"", "Full Name", "Given",
      "en-US", "https://avatar.com/avatar.png");
  signin::SimulateAccountImageFetch(
      identity_test_env()->identity_manager(), account_info.GetAccountId(),
      "https://avatar.com/avatar.png",
      gfx::Image(gfx::test::CreateImageSkia(96, 96, SK_ColorBLUE)));

  CreateNoTargetDeviceBubble();

  views::Label* email_label = FindLabelWithText(u"user@host.com");
  ASSERT_NE(nullptr, email_label);
  ASSERT_NE(nullptr, email_label->parent());
  ASSERT_EQ(2u, email_label->parent()->children().size());
  auto* avatar_view = views::AsViewClass<views::ImageView>(
      email_label->parent()->children()[0]);
  ASSERT_NE(nullptr, avatar_view);
  ASSERT_FALSE(avatar_view->GetImageModel().IsEmpty());
  EXPECT_EQ(gfx::Size(24, 24), avatar_view->GetImageModel().Size());
  // The center pixel of the masked circular avatar should reflect the fetched
  // blue image rather than the neutral placeholder icon, while the corner stays
  // transparent from circular masking.
  const SkBitmap* bitmap =
      avatar_view->GetImageModel().GetImage().AsImageSkia().bitmap();
  ASSERT_NE(nullptr, bitmap);
  EXPECT_EQ(SK_ColorBLUE, bitmap->getColor(12, 12));
  EXPECT_EQ(0u, SkColorGetA(bitmap->getColor(0, 0)));

  ui::AXNodeData node_data;
  avatar_view->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_TRUE(node_data.HasState(ax::mojom::State::kInvisible));
}

}  // namespace send_tab_to_self
