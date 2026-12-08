// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/cocoa/renderer_context_menu/render_view_context_menu_mac.h"

#include <memory>
#include <optional>
#include <vector>

#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "chrome/browser/spellchecker/spellcheck_factory.h"
#include "chrome/browser/spellchecker/spellcheck_service.h"
#include "chrome/browser/ui/cocoa/test/cocoa_test_helper.h"
#include "chrome/test/base/testing_profile.h"
#include "components/permissions/permission_prompt.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/permission_uma_constants.h"
#include "components/permissions/request_type.h"
#include "components/permissions/test/mock_permission_request.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_permission_manager.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/menus/cocoa/text_services_context_menu.h"
#include "url/gurl.h"

namespace {

std::unique_ptr<KeyedService> BuildSpellcheckService(
    content::BrowserContext* context) {
  return std::make_unique<SpellcheckService>(static_cast<Profile*>(context));
}

class RenderViewContextMenuMacTest : public testing::Test {
 public:
  void SetUp() override {
    testing::Test::SetUp();
    testing_profile_ = TestingProfile::Builder().Build();
    SpellcheckServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        testing_profile_.get(), base::BindRepeating(&BuildSpellcheckService));

    auto site_instance = content::SiteInstance::Create(testing_profile_.get());
    contents_ = content::WebContentsTester::CreateTestWebContents(
        testing_profile_.get(), std::move(site_instance));
  }

  std::unique_ptr<RenderViewContextMenuMac> MakeMenuWithSelectionText(
      const std::string& text,
      const std::string& user_added_word = "") {
    content::ContextMenuParams params;
    params.selection_text = base::UTF8ToUTF16(text);

    if (!user_added_word.empty()) {
      SpellcheckService* spellcheck =
          SpellcheckServiceFactory::GetForContext(testing_profile_.get());
      spellcheck->GetCustomDictionary()->AddWord(user_added_word);
    }

    auto menu = std::make_unique<RenderViewContextMenuMac>(
        *contents_->GetPrimaryMainFrame(), params, /*is_paste_enabled=*/false,
        /*is_paste_and_match_style_enabled=*/false);
    menu->InitToolkitMenu();
    return menu;
  }

  content::WebContents* contents() { return contents_.get(); }
  void ResetContents() { contents_.reset(); }
  TestingProfile* testing_profile() { return testing_profile_.get(); }

 private:
  CocoaTestHelper cocoa_helper_;
  content::BrowserTaskEnvironment task_environment_{
      content::BrowserTaskEnvironment::IO_MAINLOOP};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> testing_profile_;
  std::unique_ptr<content::WebContents> contents_;
};

bool MenuHasItemWithCommand(const ui::MenuModel& menu, int command) {
  for (size_t i = 0; i < menu.GetItemCount(); ++i) {
    if (menu.GetTypeAt(i) == ui::MenuModel::TYPE_SUBMENU) {
      ui::MenuModel* submenu = menu.GetSubmenuModelAt(i);
      if (MenuHasItemWithCommand(*submenu, command)) {
        return true;
      }
    }
    if (menu.GetCommandIdAt(i) == command) {
      return true;
    }
  }
  return false;
}

bool MenuHasSpeechItems(RenderViewContextMenuMac* menu) {
  using Commands = ui::TextServicesContextMenu::MenuCommands;
  const ui::MenuModel& model = menu->menu_model();

  return MenuHasItemWithCommand(model, Commands::kSpeechStartSpeaking) &&
         MenuHasItemWithCommand(model, Commands::kSpeechStopSpeaking);
}

TEST_F(RenderViewContextMenuMacTest, SelectionImpliesSpeechItems) {
  auto menu = MakeMenuWithSelectionText("Hello");
  EXPECT_TRUE(MenuHasSpeechItems(menu.get()));
}

TEST_F(RenderViewContextMenuMacTest, NoSelectionImpliesNoSpeechItems) {
  auto menu = MakeMenuWithSelectionText("");
  EXPECT_FALSE(MenuHasSpeechItems(menu.get()));
}

TEST_F(RenderViewContextMenuMacTest,
       RemoveFromDictionaryPresentForUserAddedWord) {
  auto menu = MakeMenuWithSelectionText("customword", "customword");
  EXPECT_TRUE(MenuHasItemWithCommand(menu->menu_model(),
                                     IDC_SPELLCHECK_REMOVE_FROM_DICTIONARY));
}

TEST_F(RenderViewContextMenuMacTest, RemoveFromDictionaryAbsentForNormalWord) {
  auto menu = MakeMenuWithSelectionText("Hello");
  EXPECT_FALSE(MenuHasItemWithCommand(menu->menu_model(),
                                      IDC_SPELLCHECK_REMOVE_FROM_DICTIONARY));
}

class TestPermissionControllerDelegate : public content::MockPermissionManager {
 public:
  void set_exclusion_area_bounds(std::optional<gfx::Rect> bounds) {
    exclusion_area_bounds_ = std::move(bounds);
  }

  std::optional<gfx::Rect> GetExclusionAreaBoundsInScreen(
      content::WebContents* web_contents) const override {
    return exclusion_area_bounds_;
  }

 private:
  std::optional<gfx::Rect> exclusion_area_bounds_;
};

class TestPermissionPrompt : public permissions::PermissionPrompt {
 public:
  explicit TestPermissionPrompt(const gfx::Rect& bounds_in_screen)
      : bounds_in_screen_(bounds_in_screen) {}

  ~TestPermissionPrompt() override = default;

  bool UpdateAnchor() override { return true; }
  TabSwitchingBehavior GetTabSwitchingBehavior() override {
    return TabSwitchingBehavior::kDestroyPromptButKeepRequestPending;
  }
  permissions::PermissionPromptDisposition GetPromptDisposition()
      const override {
    return permissions::PermissionPromptDisposition::ANCHORED_BUBBLE;
  }
  bool IsAskPrompt() const override { return true; }
  std::optional<gfx::Rect> GetViewBoundsInScreen() const override {
    return bounds_in_screen_;
  }
  std::vector<permissions::ElementAnchoredBubbleVariant> GetPromptVariants()
      const override {
    return {};
  }
  std::optional<permissions::feature_params::PermissionElementPromptPosition>
  GetPromptPosition() const override {
    return std::nullopt;
  }

 private:
  gfx::Rect bounds_in_screen_;
};

class TestRenderViewContextMenuMac : public RenderViewContextMenuMac {
 public:
  TestRenderViewContextMenuMac(content::RenderFrameHost& render_frame_host,
                               const content::ContextMenuParams& params)
      : RenderViewContextMenuMac(render_frame_host,
                                 params,
                                 /*is_paste_enabled=*/false,
                                 /*is_paste_and_match_style_enabled=*/false) {}

  using RenderViewContextMenuMac::HasActivePermissionPrompt;
  using RenderViewContextMenuMac::StartObservingPermissionPrompts;
  using RenderViewContextMenuMac::StopObservingPermissionPrompts;

  bool cancelled() const { return cancelled_; }

 protected:
  void CancelToolkitMenu() override { cancelled_ = true; }

 private:
  bool cancelled_ = false;
};

TEST_F(RenderViewContextMenuMacTest, HasActivePermissionPromptReflectsBounds) {
  auto delegate = std::make_unique<TestPermissionControllerDelegate>();
  TestPermissionControllerDelegate* delegate_ptr = delegate.get();
  testing_profile()->SetPermissionControllerDelegate(std::move(delegate));

  content::ContextMenuParams params;
  TestRenderViewContextMenuMac menu(*contents()->GetPrimaryMainFrame(), params);

  EXPECT_FALSE(menu.HasActivePermissionPrompt());

  delegate_ptr->set_exclusion_area_bounds(gfx::Rect(10, 10, 200, 100));
  EXPECT_TRUE(menu.HasActivePermissionPrompt());

  delegate_ptr->set_exclusion_area_bounds(std::nullopt);
  EXPECT_FALSE(menu.HasActivePermissionPrompt());

  // Destroying the WebContents must fail closed without dereferencing a
  // dangling pointer.
  ResetContents();
  EXPECT_TRUE(menu.HasActivePermissionPrompt());
}

TEST_F(RenderViewContextMenuMacTest,
       CancelsOpenMenuWhenPermissionPromptAddedOrTabDeactivated) {
  permissions::PermissionRequestManager::CreateForWebContents(contents());
  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(contents());
  ASSERT_TRUE(manager);

  manager->set_view_factory_for_testing(base::BindLambdaForTesting(
      [](content::WebContents*, permissions::PermissionPrompt::Delegate*)
          -> std::unique_ptr<permissions::PermissionPrompt> {
        return std::make_unique<TestPermissionPrompt>(
            gfx::Rect(10, 10, 200, 100));
      }));

  content::ContextMenuParams params;
  TestRenderViewContextMenuMac menu(*contents()->GetPrimaryMainFrame(), params);
  menu.StartObservingPermissionPrompts();
  EXPECT_FALSE(menu.cancelled());

  auto request = std::make_unique<permissions::MockPermissionRequest>(
      GURL("https://example.com"), permissions::RequestType::kGeolocation);
  manager->AddRequest(contents()->GetPrimaryMainFrame(), std::move(request));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return manager->IsRequestInProgress(); }));
  EXPECT_TRUE(menu.cancelled());

  // Verify tab deactivation also cancels an open menu.
  TestRenderViewContextMenuMac menu2(*contents()->GetPrimaryMainFrame(),
                                     params);
  menu2.StartObservingPermissionPrompts();
  EXPECT_FALSE(menu2.cancelled());
  manager->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_TRUE(menu2.cancelled());
}

}  // namespace
