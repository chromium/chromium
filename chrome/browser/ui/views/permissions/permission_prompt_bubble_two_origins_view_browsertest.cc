// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/permissions/permission_prompt_bubble_two_origins_view.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/permissions/permission_prompt_style.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/permissions/permission_util.h"
#include "components/permissions/request_type.h"
#include "components/permissions/test/mock_permission_request.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "ui/gfx/range/range.h"
#include "ui/gfx/text_utils.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace {

class TestDelegateTwoOrigins : public permissions::PermissionPrompt::Delegate {
 private:
  const GURL embedding_origin_;

 public:
  explicit TestDelegateTwoOrigins(
      const GURL& requesting_origin,
      const GURL& embedding_origin,
      const std::vector<permissions::RequestType> request_types)
      : embedding_origin_(embedding_origin) {
    requests_ = base::ToVector(
        request_types,
        [&](auto& request_type)
            -> std::unique_ptr<permissions::PermissionRequest> {
          return std::make_unique<permissions::MockPermissionRequest>(
              requesting_origin, request_type);
        });
    raw_requests_ = base::ToVector(
        requests_,
        [](const auto& request) -> raw_ptr<permissions::PermissionRequest> {
          return request.get();
        });
  }

  const std::vector<std::unique_ptr<permissions::PermissionRequest>>& Requests()
      const override {
    return requests_;
  }

  GURL GetRequestingOrigin() const override {
    return raw_requests_.front()->requesting_origin();
  }

  GURL GetEmbeddingOrigin() const override { return embedding_origin_; }

  void Accept(const PromptOptions& prompt_options) override {}
  void AcceptThisTime(const PromptOptions& prompt_options) override {}
  void Deny(const PromptOptions& prompt_options) override {}
  void Dismiss(const PromptOptions& prompt_options) override {}
  void Ignore(const PromptOptions& prompt_options) override {}
  GeolocationAccuracy GetInitialGeolocationAccuracySelection() const override {
    NOTREACHED();
  }
  void FinalizeCurrentRequests() override {}
  void OpenHelpCenterLink(const ui::Event& event) override {}
  void PreIgnoreQuietPrompt() override {}
  void SetManageClicked() override {}
  void SetLearnMoreClicked() override {}
  void SetHatsShownCallback(base::OnceCallback<void()> callback) override {}
  void SwitchToLoudPrompt() override {}

  std::optional<permissions::GeolocationPromptType> GetGeolocationPromptType()
      const override {
    return std::nullopt;
  }

  bool WasCurrentRequestAlreadyDisplayed() override { return false; }
  bool ShouldDropCurrentRequestIfCannotShowQuietly() const override {
    return false;
  }
  bool ShouldCurrentRequestUseQuietUI() const override { return false; }
  std::optional<permissions::PermissionUiSelector::QuietUiReason>
  ReasonForUsingQuietUi() const override {
    return std::nullopt;
  }
  void SetDismissOnTabClose() override {}
  void SetPromptShown() override {}
  void SetDecisionTime() override {}
  bool RecreateView() override { return false; }
  const permissions::PermissionPrompt* GetCurrentPrompt() const override {
    return nullptr;
  }

  base::WeakPtr<permissions::PermissionPrompt::Delegate> GetWeakPtr() override {
    return weak_factory_.GetWeakPtr();
  }

  content::WebContents* GetAssociatedWebContents() override { return nullptr; }

 private:
  std::vector<std::unique_ptr<permissions::PermissionRequest>> requests_;
  std::vector<raw_ptr<permissions::PermissionRequest>> raw_requests_;
  base::WeakPtrFactory<TestDelegateTwoOrigins> weak_factory_{this};
};

views::Label* FindTitleLabel(PermissionPromptBubbleBaseView* bubble) {
  views::View* title_container = bubble->GetBubbleFrameView()->title();
  for (views::View* child : title_container->children()) {
    if (auto* label = views::AsViewClass<views::Label>(child)) {
      return label;
    }
  }
  return nullptr;
}

gfx::Range FindDomainTldRange(std::u16string_view text,
                              std::u16string_view domain) {
  constexpr std::u16string_view kTld = u".com";
  const size_t domain_pos = text.find(domain);
  if (domain_pos == std::u16string_view::npos || !domain.ends_with(kTld)) {
    return gfx::Range::InvalidRange();
  }
  const size_t tld_start = domain_pos + domain.size() - kTld.size();
  return gfx::Range(tld_start, tld_start + kTld.size());
}

}  // namespace

class PermissionPromptBubbleTwoOriginsViewBrowserTest
    : public InProcessBrowserTest {
 public:
  std::unique_ptr<PermissionPromptBubbleBaseView> CreateBubble(
      TestDelegateTwoOrigins* delegate) {
    return std::make_unique<PermissionPromptBubbleTwoOriginsView>(
        browser()->GetActiveTabInterface()->GetContents(),
        delegate->GetWeakPtr(), PermissionPromptStyle::kBubbleOnly);
  }
};

IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleTwoOriginsViewBrowserTest,
                       TitleMentionsRequestingOriginAndPermission) {
  TestDelegateTwoOrigins delegate(GURL("https://www.test.requesting.com"),
                                  GURL("https://www.test.embedding.com"),
                                  {permissions::RequestType::kStorageAccess});
  auto bubble = CreateBubble(&delegate);

  const auto title = base::UTF16ToUTF8(bubble->GetWindowTitle());
  EXPECT_PRED_FORMAT2(::testing::IsSubstring,
                      "information they've saved about you", title);
  // The scheme is not included. Only the origin should be visible.
  EXPECT_PRED_FORMAT2(::testing::IsSubstring, "requesting.com", title);
  EXPECT_PRED_FORMAT2(::testing::IsNotSubstring, "https://", title);
  EXPECT_PRED_FORMAT2(::testing::IsNotSubstring, "www", title);
  EXPECT_PRED_FORMAT2(::testing::IsNotSubstring, "test.requesting", title);
  EXPECT_PRED_FORMAT2(::testing::IsNotSubstring, "test.embedding", title);
}

IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleTwoOriginsViewBrowserTest,
                       DiesIfPermissionNotAllowed) {
  TestDelegateTwoOrigins delegate(GURL("https://www.test.requesting.com"),
                                  GURL("https://www.test.embedding.com"),
                                  {permissions::RequestType::kCameraStream});
  EXPECT_DEATH_IF_SUPPORTED(CreateBubble(&delegate), "");
}

IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleTwoOriginsViewBrowserTest,
                       DescriptionMentionsTwoOriginsAndPermission) {
  TestDelegateTwoOrigins delegate(GURL("https://www.test.requesting.com"),
                                  GURL("https://www.test.embedding.com"),
                                  {permissions::RequestType::kStorageAccess});
  auto bubble = CreateBubble(&delegate);

  auto* label_description = static_cast<views::Label*>(
      bubble->GetViewByID(permissions::PermissionPromptViewID::
                              VIEW_ID_PERMISSION_PROMPT_EXTRA_TEXT));
  EXPECT_TRUE(label_description);

  // The scheme is not included. Only the origin should be visible.
  const auto description = base::UTF16ToUTF8(label_description->GetText());
  EXPECT_PRED_FORMAT2(::testing::IsSubstring, "requesting.com", description);
  EXPECT_PRED_FORMAT2(::testing::IsSubstring, "embedding.com", description);
  EXPECT_PRED_FORMAT2(::testing::IsNotSubstring, "https://", description);
  EXPECT_PRED_FORMAT2(::testing::IsNotSubstring, "www", description);
  EXPECT_PRED_FORMAT2(::testing::IsNotSubstring, "test.requesting",
                      description);
}

IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleTwoOriginsViewBrowserTest,
                       LinkIsPresent) {
  TestDelegateTwoOrigins delegate(GURL("https://www.test.requesting.com"),
                                  GURL("https://www.test.embedding.com"),
                                  {permissions::RequestType::kStorageAccess});
  auto bubble = CreateBubble(&delegate);

  auto* label_with_link = static_cast<views::StyledLabel*>(bubble->GetViewByID(
      permissions::PermissionPromptViewID::VIEW_ID_PERMISSION_PROMPT_LINK));
  EXPECT_TRUE(label_with_link);
  const auto link = base::UTF16ToUTF8(label_with_link->GetText());
  EXPECT_PRED_FORMAT2(::testing::IsSubstring, "Learn more", link);
}

IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleTwoOriginsViewBrowserTest,
                       LongHyphenFreeOriginWrapsWithoutTruncation) {
  constexpr std::u16string_view kRequestingDomain =
      u"accountsgooglecomsecuresigninverificationgatewayportalmailhelpsupportac"
      u"countrecovery.com";
  constexpr std::u16string_view kEmbeddingDomain =
      u"myfavoritenewssitewithaverylonghyphenfreedomainnameforembeddingthirdpar"
      u"tycontenthere.com";
  TestDelegateTwoOrigins delegate(
      GURL("https://" + base::UTF16ToUTF8(kRequestingDomain)),
      GURL("https://" + base::UTF16ToUTF8(kEmbeddingDomain)),
      {permissions::RequestType::kStorageAccess});
  auto* bubble = CreateBubble(&delegate).release();
  bubble->Show();
  base::ScopedClosureRunner close_bubble(base::BindOnce(
      &views::Widget::CloseNow, base::Unretained(bubble->GetWidget())));
  bubble->GetWidget()->LayoutRootViewIfNecessary();

  views::Label* title_label = FindTitleLabel(bubble);
  ASSERT_NE(title_label, nullptr);
  ASSERT_GT(title_label->width(), 0);
  EXPECT_TRUE(title_label->GetAllowCharacterBreak());
  EXPECT_EQ(title_label->GetMaxLines(), 0u);
  title_label->GetHeightForWidth(title_label->width());
  EXPECT_GT(title_label->GetRequiredLines(), 1u);
  const gfx::Range title_tld_range =
      FindDomainTldRange(title_label->GetText(), kRequestingDomain);
  ASSERT_TRUE(title_tld_range.IsValid());
  EXPECT_FALSE(title_label->GetSubstringBounds(title_tld_range).empty());
  EXPECT_FALSE(title_label->IsDisplayTextTruncated());
  EXPECT_EQ(title_label->GetDisplayTextForTesting(), title_label->GetText());

  auto* extra_text_label = views::AsViewClass<views::Label>(
      bubble->GetViewByID(permissions::PermissionPromptViewID::
                              VIEW_ID_PERMISSION_PROMPT_EXTRA_TEXT));
  ASSERT_NE(extra_text_label, nullptr);
  ASSERT_GT(extra_text_label->width(), 0);
  EXPECT_GT(
      gfx::GetStringWidth(kRequestingDomain, extra_text_label->font_list()),
      extra_text_label->width());
  EXPECT_GT(
      gfx::GetStringWidth(kEmbeddingDomain, extra_text_label->font_list()),
      extra_text_label->width());
  EXPECT_TRUE(extra_text_label->GetAllowCharacterBreak());
  extra_text_label->GetHeightForWidth(extra_text_label->width());
  const gfx::Range requesting_tld_range =
      FindDomainTldRange(extra_text_label->GetText(), kRequestingDomain);
  ASSERT_TRUE(requesting_tld_range.IsValid());
  EXPECT_FALSE(
      extra_text_label->GetSubstringBounds(requesting_tld_range).empty());
  const gfx::Range embedding_tld_range =
      FindDomainTldRange(extra_text_label->GetText(), kEmbeddingDomain);
  ASSERT_TRUE(embedding_tld_range.IsValid());
  EXPECT_FALSE(
      extra_text_label->GetSubstringBounds(embedding_tld_range).empty());
  EXPECT_FALSE(extra_text_label->IsDisplayTextTruncated());
}

IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleTwoOriginsViewBrowserTest,
                       VeryLongOriginExceedingFourLinesIsNotElided) {
  const std::string long_host = std::string(120, 'w') + ".com";
  TestDelegateTwoOrigins delegate(GURL("https://" + long_host),
                                  GURL("https://embedding.com"),
                                  {permissions::RequestType::kStorageAccess});
  auto* bubble = CreateBubble(&delegate).release();
  bubble->Show();
  base::ScopedClosureRunner close_bubble(base::BindOnce(
      &views::Widget::CloseNow, base::Unretained(bubble->GetWidget())));
  bubble->GetWidget()->LayoutRootViewIfNecessary();

  views::Label* title_label = FindTitleLabel(bubble);
  ASSERT_NE(title_label, nullptr);
  ASSERT_GT(title_label->width(), 0);
  EXPECT_TRUE(title_label->GetAllowCharacterBreak());
  EXPECT_EQ(title_label->GetMaxLines(), 0u);
  title_label->GetHeightForWidth(title_label->width());
  EXPECT_GT(title_label->GetRequiredLines(), 4u);
  EXPECT_FALSE(title_label->IsDisplayTextTruncated());
  EXPECT_EQ(title_label->GetDisplayTextForTesting(), title_label->GetText());
  const gfx::Range tld_range =
      FindDomainTldRange(title_label->GetText(), base::UTF8ToUTF16(long_host));
  ASSERT_TRUE(tld_range.IsValid());
  EXPECT_FALSE(title_label->GetSubstringBounds(tld_range).empty());
}
