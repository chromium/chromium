// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/run_until.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/page_specific_content_settings_delegate.h"
#include "chrome/browser/permissions/permission_manager_factory.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/permissions/features.h"
#include "components/permissions/permission_manager.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/test/mock_permission_prompt_factory.h"
#include "content/public/browser/permission_descriptor_util.h"
#include "content/public/browser/permission_request_description.h"
#include "content/public/browser/permission_result.h"
#include "extensions/buildflags/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/location_bar/location_bar_override_data.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/browser/view_type_utils.h"
#include "extensions/common/mojom/view_type.mojom.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "components/location/android/location_settings_dialog_outcome.h"
#include "components/location/android/mock_location_settings.h"
#include "components/permissions/contexts/geolocation_permission_context_android.h"
#endif

class GeolocationPermissionContextDelegateTests
    : public ChromeRenderViewHostTestHarness {
 protected:
  // ChromeRenderViewHostTestHarness:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    permissions::PermissionRequestManager::CreateForWebContents(web_contents());
    content_settings::PageSpecificContentSettings::CreateForWebContents(
        web_contents(),
        std::make_unique<PageSpecificContentSettingsDelegate>(web_contents()));
#if BUILDFLAG(IS_ANDROID)
    static_cast<permissions::GeolocationPermissionContextAndroid*>(
        PermissionManagerFactory::GetForProfile(profile())
            ->GetPermissionContextForTesting(ContentSettingsType::GEOLOCATION))
        ->SetLocationSettingsForTesting(
            std::make_unique<MockLocationSettings>());
    MockLocationSettings::SetLocationStatus(
        /*has_android_coarse_location_permission=*/true,
        /*has_android_fine_location_permission=*/true,
        /*is_system_location_setting_enabled=*/true);
    MockLocationSettings::SetCanPromptForAndroidPermission(true);
    MockLocationSettings::SetLocationSettingsDialogStatus(false /* enabled */,
                                                          GRANTED);
    MockLocationSettings::ClearHasShownLocationSettingsDialog();
#endif
  }

  void RequestPermissionFromCurrentDocument(
      blink::PermissionType permission,
      content::RenderFrameHost* render_frame_host,
      bool user_gesture,
      base::OnceCallback<void(content::PermissionResult)> callback) {
    PermissionManagerFactory::GetForProfile(profile())
        ->RequestPermissionsFromCurrentDocument(
            render_frame_host,
            content::PermissionRequestDescription(
                content::PermissionDescriptorUtil::
                    CreatePermissionDescriptorForPermissionType(permission),
                user_gesture),
            base::BindOnce(
                [](base::OnceCallback<void(content::PermissionResult)> callback,
                   const std::vector<content::PermissionResult>& result) {
                  DCHECK_EQ(result.size(), 1U);
                  std::move(callback).Run(result[0]);
                },
                std::move(callback)));
  }

  content::PermissionResult GetPermissionResultForOriginWithoutContext(
      Profile* profile,
      blink::PermissionType permission,
      const url::Origin& origin) {
    return PermissionManagerFactory::GetForProfile(profile)
        ->GetPermissionResultForOriginWithoutContext(
            content::PermissionDescriptorUtil::
                CreatePermissionDescriptorForPermissionType(permission),
            origin, origin);
  }
};

TEST_F(GeolocationPermissionContextDelegateTests, TabContentSettingIsUpdated) {
  GURL requesting_frame_url("https://www.example.com/geolocation");
  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents());
  permissions::MockPermissionPromptFactory mock_prompt_factory(manager);
  NavigateAndCommit(requesting_frame_url);
  manager->DocumentOnLoadCompletedInPrimaryMainFrame();

  base::RunLoop run_loop;
  RequestPermissionFromCurrentDocument(
      blink::PermissionType::GEOLOCATION, main_rfh(), true,
      base::BindOnce(
          [](base::RunLoop* run_loop, content::PermissionResult result) {
            EXPECT_EQ(result.status, blink::mojom::PermissionStatus::GRANTED);
            run_loop->Quit();
          },
          &run_loop));
  ASSERT_TRUE(base::test::RunUntil(
      [manager] { return manager->IsRequestInProgress(); }));
  manager->Accept(/*prompt_options=*/std::monostate());
  run_loop.Run();
  content_settings::PageSpecificContentSettings* content_settings =
      content_settings::PageSpecificContentSettings::GetForFrame(
          web_contents()->GetPrimaryMainFrame());
  EXPECT_TRUE(
      content_settings->IsContentAllowed(ContentSettingsType::GEOLOCATION));
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
TEST_F(GeolocationPermissionContextDelegateTests,
       ComponentViewWithoutLocationBarOverrideIsDenied) {
  GURL requesting_frame_url("https://www.example.com/geolocation");
  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents());
  permissions::MockPermissionPromptFactory mock_prompt_factory(manager);
  extensions::SetViewType(web_contents(),
                          extensions::mojom::ViewType::kComponent);
  NavigateAndCommit(requesting_frame_url);
  manager->DocumentOnLoadCompletedInPrimaryMainFrame();

  base::RunLoop run_loop;
  RequestPermissionFromCurrentDocument(
      blink::PermissionType::GEOLOCATION, main_rfh(), /*user_gesture=*/true,
      base::BindOnce(
          [](base::RunLoop* run_loop, content::PermissionResult result) {
            EXPECT_EQ(result.status, blink::mojom::PermissionStatus::DENIED);
            run_loop->Quit();
          },
          &run_loop));
  run_loop.Run();
  EXPECT_FALSE(manager->IsRequestInProgress());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(GeolocationPermissionContextDelegateTests,
       ComponentViewWithLocationBarOverrideCanPrompt) {
  GURL requesting_frame_url("https://www.example.com/geolocation");
  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents());
  permissions::MockPermissionPromptFactory mock_prompt_factory(manager);
  extensions::SetViewType(web_contents(),
                          extensions::mojom::ViewType::kComponent);
  location_bar::LocationBarOverrideData::CreateForWebContents(
      web_contents(), /*location_bar=*/nullptr);
  NavigateAndCommit(requesting_frame_url);
  manager->DocumentOnLoadCompletedInPrimaryMainFrame();

  base::RunLoop run_loop;
  RequestPermissionFromCurrentDocument(
      blink::PermissionType::GEOLOCATION, main_rfh(), /*user_gesture=*/true,
      base::BindOnce(
          [](base::RunLoop* run_loop, content::PermissionResult result) {
            EXPECT_EQ(result.status, blink::mojom::PermissionStatus::GRANTED);
            run_loop->Quit();
          },
          &run_loop));
  ASSERT_TRUE(base::test::RunUntil(
      [manager] { return manager->IsRequestInProgress(); }));
  manager->Accept(/*prompt_options=*/std::monostate());
  run_loop.Run();
}
#endif  // !BUILDFLAG(IS_ANDROID)
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
