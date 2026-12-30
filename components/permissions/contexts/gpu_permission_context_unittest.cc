// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/permissions/contexts/gpu_permission_context.h"

#include <memory>
#include <optional>

#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/permissions/permission_request_data.h"
#include "components/permissions/permission_request_id.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/permissions_client.h"
#include "components/permissions/test/test_permissions_client.h"
#include "content/public/browser/permission_descriptor_util.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom-shared.h"
#include "url/gurl.h"

namespace permissions {

using blink::mojom::PermissionStatus;

class GpuPermissionContextTest : public testing::Test {
 protected:
  explicit GpuPermissionContextTest(bool feature_enabled) {
    feature_list_.InitWithFeatureState(::features::kGpuApiPermission,
                                       feature_enabled);
  }

  PermissionStatus GetPermissionStatus(
      const GURL& url = GURL("https://www.example.com")) {
    GpuPermissionContext context(&browser_context_);
    return context
        .GetPermissionStatus(content::PermissionDescriptorUtil::
                                 CreatePermissionDescriptorForPermissionType(
                                     blink::PermissionType::GPU),
                             /*render_frame_host=*/nullptr, url, url)
        .status;
  }

 private:
  // Must be initialized before `task_environment_`.
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  content::TestBrowserContext browser_context_;
  TestPermissionsClient client_;
};

class GpuPermissionContextInactiveTest : public GpuPermissionContextTest {
 protected:
  GpuPermissionContextInactiveTest()
      : GpuPermissionContextTest(/*feature_enabled=*/false) {}
};

class GpuPermissionContextActiveTest : public GpuPermissionContextTest {
 protected:
  GpuPermissionContextActiveTest()
      : GpuPermissionContextTest(/*feature_enabled=*/true) {}
};

// Requests without a frame, e.g. from workers.
TEST_F(GpuPermissionContextInactiveTest, GrantedWithoutFrame) {
  EXPECT_EQ(PermissionStatus::GRANTED, GetPermissionStatus());
}

TEST_F(GpuPermissionContextInactiveTest, GrantedWithoutFrameOnInsecureOrigin) {
  EXPECT_EQ(PermissionStatus::GRANTED,
            GetPermissionStatus(GURL("http://www.example.com")));
}

TEST_F(GpuPermissionContextActiveTest, DeniedWithoutFrame) {
  EXPECT_EQ(PermissionStatus::DENIED, GetPermissionStatus());
}

class GpuPermissionContextFrameTest
    : public content::RenderViewHostTestHarness {
 protected:
  explicit GpuPermissionContextFrameTest(bool feature_enabled) {
    feature_list_.InitWithFeatureState(::features::kGpuApiPermission,
                                       feature_enabled);
  }

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL("https://www.example.com"));
  }

  content::RenderFrameHost* AddChildFrame(const GURL& url) {
    content::RenderFrameHost* child =
        content::RenderFrameHostTester::For(main_rfh())->AppendChild("child");
    return content::NavigationSimulator::NavigateAndCommitFromDocument(url,
                                                                       child);
  }

  PermissionStatus GetPermissionStatus(content::RenderFrameHost* rfh) {
    GpuPermissionContext context(browser_context());
    return context
        .GetPermissionStatus(content::PermissionDescriptorUtil::
                                 CreatePermissionDescriptorForPermissionType(
                                     blink::PermissionType::GPU),
                             rfh, rfh->GetLastCommittedOrigin().GetURL(),
                             main_rfh()->GetLastCommittedOrigin().GetURL())
        .status;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  TestPermissionsClient client_;
};

class GpuPermissionContextInactiveFrameTest
    : public GpuPermissionContextFrameTest {
 protected:
  GpuPermissionContextInactiveFrameTest()
      : GpuPermissionContextFrameTest(/*feature_enabled=*/false) {}
};

class GpuPermissionContextActiveFrameTest
    : public GpuPermissionContextFrameTest {
 protected:
  GpuPermissionContextActiveFrameTest()
      : GpuPermissionContextFrameTest(/*feature_enabled=*/true) {}
};

TEST_F(GpuPermissionContextActiveFrameTest, MainFrameAsks) {
  EXPECT_EQ(PermissionStatus::ASK, GetPermissionStatus(main_rfh()));
}

TEST_F(GpuPermissionContextActiveFrameTest, MainFrameAsksOnInsecureOrigin) {
  NavigateAndCommit(GURL("http://www.example.com"));
  EXPECT_EQ(PermissionStatus::ASK, GetPermissionStatus(main_rfh()));
}

TEST_F(GpuPermissionContextActiveFrameTest, SameOriginIframeFollowsMainFrame) {
  content::RenderFrameHost* child =
      AddChildFrame(GURL("https://www.example.com/frame.html"));
  EXPECT_EQ(PermissionStatus::ASK, GetPermissionStatus(child));
}

TEST_F(GpuPermissionContextActiveFrameTest, CrossOriginIframeDenied) {
  content::RenderFrameHost* child = AddChildFrame(GURL("https://other.test"));
  EXPECT_EQ(PermissionStatus::DENIED, GetPermissionStatus(child));
}

TEST_F(GpuPermissionContextActiveFrameTest, SameSiteCrossOriginIframeDenied) {
  content::RenderFrameHost* child =
      AddChildFrame(GURL("https://sub.example.com"));
  EXPECT_EQ(PermissionStatus::DENIED, GetPermissionStatus(child));
}

// A frame that is same-origin with the main frame is still denied if it has a
// cross-origin ancestor.
TEST_F(GpuPermissionContextActiveFrameTest, CrossOriginAncestorDenied) {
  content::RenderFrameHost* cross_origin_child =
      AddChildFrame(GURL("https://other.test"));
  content::RenderFrameHost* grandchild =
      content::RenderFrameHostTester::For(cross_origin_child)
          ->AppendChild("grandchild");
  grandchild = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://www.example.com/frame.html"), grandchild);
  EXPECT_EQ(PermissionStatus::DENIED, GetPermissionStatus(grandchild));
}

TEST_F(GpuPermissionContextInactiveFrameTest, CrossOriginIframeGranted) {
  content::RenderFrameHost* child = AddChildFrame(GURL("https://other.test"));
  EXPECT_EQ(PermissionStatus::GRANTED, GetPermissionStatus(child));
}

class GpuPermissionContextRequestTest : public GpuPermissionContextFrameTest {
 protected:
  explicit GpuPermissionContextRequestTest(bool feature_enabled)
      : GpuPermissionContextFrameTest(feature_enabled) {}

  void SetUp() override {
    GpuPermissionContextFrameTest::SetUp();
    PermissionRequestManager::CreateForWebContents(web_contents());
  }

  void SetContentSetting(ContentSetting setting) {
    PermissionsClient::Get()
        ->GetSettingsMap(browser_context())
        ->SetContentSettingDefaultScope(url_, url_, ContentSettingsType::GPU,
                                        setting);
  }

  ContentSetting GetContentSetting() {
    return PermissionsClient::Get()
        ->GetSettingsMap(browser_context())
        ->GetContentSetting(url_, url_, ContentSettingsType::GPU);
  }

  // Requests the permission from the main frame and returns the result, or
  // nullopt if the request didn't finish synchronously (e.g. a prompt).
  std::optional<PermissionStatus> RequestPermission() {
    GpuPermissionContext context(browser_context());
    std::optional<PermissionStatus> status;
    context.RequestPermission(
        std::make_unique<PermissionRequestData>(
            content::PermissionDescriptorUtil::
                CreatePermissionDescriptorForPermissionType(
                    blink::PermissionType::GPU),
            PermissionRequestID(main_rfh()->GetGlobalId(),
                                PermissionRequestID::RequestLocalId()),
            /*user_gesture=*/true, url_),
        base::BindOnce(
            [](std::optional<PermissionStatus>* status,
               content::PermissionResult result) { *status = result.status; },
            &status));
    return status;
  }

  bool HasPendingPrompt() const {
    return PermissionRequestManager::FromWebContents(web_contents())
        ->has_pending_requests();
  }

 private:
  const GURL url_{"https://www.example.com"};
};

class GpuPermissionContextActiveRequestTest
    : public GpuPermissionContextRequestTest {
 protected:
  GpuPermissionContextActiveRequestTest()
      : GpuPermissionContextRequestTest(/*feature_enabled=*/true) {}
};

class GpuPermissionContextInactiveRequestTest
    : public GpuPermissionContextRequestTest {
 protected:
  GpuPermissionContextInactiveRequestTest()
      : GpuPermissionContextRequestTest(/*feature_enabled=*/false) {}
};

// A site without a decision is denied without a prompt, and stays undecided.
TEST_F(GpuPermissionContextActiveRequestTest, DeniedWithoutPromptAtDefault) {
  EXPECT_EQ(PermissionStatus::DENIED, RequestPermission());
  EXPECT_FALSE(HasPendingPrompt());
  EXPECT_EQ(CONTENT_SETTING_ASK, GetContentSetting());
}

TEST_F(GpuPermissionContextActiveRequestTest, GrantedWhenAllowed) {
  SetContentSetting(CONTENT_SETTING_ALLOW);
  EXPECT_EQ(PermissionStatus::GRANTED, RequestPermission());
  EXPECT_FALSE(HasPendingPrompt());
}

TEST_F(GpuPermissionContextActiveRequestTest, DeniedWhenBlocked) {
  SetContentSetting(CONTENT_SETTING_BLOCK);
  EXPECT_EQ(PermissionStatus::DENIED, RequestPermission());
  EXPECT_FALSE(HasPendingPrompt());
}

TEST_F(GpuPermissionContextInactiveRequestTest, Granted) {
  EXPECT_EQ(PermissionStatus::GRANTED, RequestPermission());
  EXPECT_FALSE(HasPendingPrompt());
}

}  // namespace permissions
