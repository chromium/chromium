// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/page_info/page_info_bubble_view.h"

#include <memory>
#include <string_view>

#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/values_test_util.h"
#include "build/build_config.h"
#include "chrome/browser/bluetooth/bluetooth_chooser_context_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/content_settings/page_specific_content_settings_delegate.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/page_info/merchant_trust_service_factory.h"
#include "chrome/browser/permissions/system/system_permission_settings.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/hats/mock_trust_safety_sentiment_service.h"
#include "chrome/browser/ui/hats/trust_safety_sentiment_service_factory.h"
#include "chrome/browser/ui/views/controls/hover_button.h"
#include "chrome/browser/ui/views/controls/rich_controls_container_view.h"
#include "chrome/browser/ui/views/controls/rich_hover_button.h"
#include "chrome/browser/ui/views/page_info/chosen_object_view.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_specification.h"
#include "chrome/browser/ui/views/page_info/page_info_main_view.h"
#include "chrome/browser/ui/views/page_info/page_info_permission_content_view.h"
#include "chrome/browser/ui/views/page_info/page_info_security_content_view.h"
#include "chrome/browser/ui/views/page_info/page_info_view_factory.h"
#include "chrome/browser/ui/views/page_info/permission_toggle_row_view.h"
#include "chrome/browser/usb/usb_chooser_context.h"
#include "chrome/browser/usb/usb_chooser_context_factory.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "chrome/test/views/chrome_test_views_delegate.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/content_settings/core/browser/content_settings_registry.h"
#include "components/content_settings/core/browser/content_settings_uma_util.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/cookie_controls_state.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/history/core/browser/history_service.h"
#include "components/page_info/core/features.h"
#include "components/page_info/core/merchant_trust_service.h"
#include "components/page_info/page_info_ui_delegate.h"
#include "components/permissions/contexts/bluetooth_chooser_context.h"
#include "components/permissions/permission_decision_auto_blocker.h"
#include "components/permissions/permission_recovery_success_rate_tracker.h"
#include "components/permissions/permission_uma_util.h"
#include "components/permissions/permission_util.h"
#include "components/permissions/permissions_client.h"
#include "components/prefs/testing_pref_service.h"
#include "components/privacy_sandbox/privacy_sandbox_features.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/ssl_status.h"
#include "content/public/common/buildflags.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_contents_factory.h"
#include "media/base/media_switches.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/base/features.h"
#include "net/cert/cert_status_flags.h"
#include "net/ssl/ssl_connection_status_flags.h"
#include "net/ssl/ssl_info.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "services/device/public/cpp/test/fake_usb_device_manager.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/bluetooth/web_bluetooth_device_id.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/event_utils.h"
#include "ui/gfx/range/range.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/toggle_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/scoped_views_test_helper.h"
#include "ui/views/test/test_views.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view_utils.h"

#if BUILDFLAG(ENABLE_PLUGINS)
#include "chrome/browser/plugins/chrome_plugin_service_filter.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "components/account_id/account_id.h"
#include "components/user_manager/scoped_user_manager.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

const char* kUrl = "http://www.example.com/index.html";
const char* kSecureUrl = "https://www.example.com/index.html";
std::u16string kHostname = u"example.com";

namespace test {

class PageInfoBubbleViewTestApi {
 public:
  PageInfoBubbleViewTestApi(gfx::NativeWindow parent,
                            content::WebContents* web_contents)
      : bubble_delegate_(nullptr),
        parent_(parent),
        web_contents_(web_contents) {
    CreateView();
  }

  PageInfoBubbleViewTestApi(const PageInfoBubbleViewTestApi&) = delete;
  PageInfoBubbleViewTestApi& operator=(const PageInfoBubbleViewTestApi&) =
      delete;

  void CreateView(base::RepeatingClosure open_extensions_menu_callback =
                      base::RepeatingClosure(),
                  const GURL& url = GURL(kUrl)) {
    if (bubble_delegate_) {
      bubble_delegate_->GetWidget()->CloseNow();
    }

    PageInfoBubbleSpecification::Builder builder(views::BubbleAnchor(), parent_,
                                                 web_contents_, url);
    builder.AddPageInfoClosingCallback(
        base::BindOnce(&PageInfoBubbleViewTestApi::OnPageInfoBubbleClosed,
                       base::Unretained(this), run_loop_.QuitClosure()));
    if (!open_extensions_menu_callback.is_null()) {
      builder.SetOnExtensionsClickedCallback(
          std::move(open_extensions_menu_callback));
    }
    std::unique_ptr<PageInfoBubbleSpecification> specification =
        builder.Build();

    auto* const bubble = static_cast<PageInfoBubbleView*>(
        PageInfoBubbleView::CreatePageInfoBubble(std::move(specification)));
    presenter_ = bubble->presenter_for_testing();
    navigation_handler_ = bubble;
    bubble_delegate_ = bubble;
  }

  views::View* current_view() {
    return bubble_delegate_->GetViewByID(
        PageInfoViewFactory::VIEW_ID_PAGE_INFO_CURRENT_VIEW);
  }
  PageInfoMainView* main_view() {
    return static_cast<PageInfoMainView*>(current_view());
  }
  bool reload_prompt() const { return *reload_prompt_; }
  views::Widget::ClosedReason closed_reason() const { return *closed_reason_; }

  views::View* permissions_view() {
    return bubble_delegate_->GetViewByID(
        PageInfoViewFactory::VIEW_ID_PAGE_INFO_PERMISSION_VIEW);
  }

  const views::View* permissions_view() const {
    return bubble_delegate_->GetViewByID(
        PageInfoViewFactory::VIEW_ID_PAGE_INFO_PERMISSION_VIEW);
  }

  views::View* cookie_button() {
    return bubble_delegate_->GetViewByID(
        PageInfoViewFactory::VIEW_ID_PAGE_INFO_LINK_OR_BUTTON_COOKIE_DIALOG);
  }

  views::View* see_extensions_button() {
    return bubble_delegate_->GetViewByID(
        PageInfoViewFactory::VIEW_ID_PAGE_INFO_LINK_OR_BUTTON_SEE_EXTENSIONS);
  }

  views::View* cookies_buttons_container_view() {
    return bubble_delegate_->GetViewByID(
        PageInfoViewFactory::VIEW_ID_PAGE_INFO_COOKIES_BUTTONS_CONTAINER);
  }
  views::View* cookies_dialog_button() {
    return bubble_delegate_->GetViewByID(
        PageInfoViewFactory::VIEW_ID_PAGE_INFO_LINK_OR_BUTTON_COOKIE_DIALOG);
  }

  views::View* blocking_third_party_cookies_row() {
    return bubble_delegate_->GetViewByID(
        PageInfoViewFactory::VIEW_ID_PAGE_INFO_BLOCK_THIRD_PARTY_COOKIES_ROW);
  }

  views::View* blocking_third_party_cookies_subtitle() {
    return bubble_delegate_->GetViewByID(
        PageInfoViewFactory::
            VIEW_ID_PAGE_INFO_BLOCK_THIRD_PARTY_COOKIES_SUBTITLE);
  }

  RichHoverButton* certificate_button() const {
    return static_cast<RichHoverButton*>(bubble_delegate_->GetViewByID(
        PageInfoViewFactory::
            VIEW_ID_PAGE_INFO_LINK_OR_BUTTON_CERTIFICATE_VIEWER));
  }

  views::View* security_summary_label() {
    return bubble_delegate_->GetViewByID(
        PageInfoViewFactory::VIEW_ID_PAGE_INFO_SECURITY_SUMMARY_LABEL);
  }

  views::StyledLabel* security_details_label() {
    return static_cast<views::StyledLabel*>(bubble_delegate_->GetViewByID(
        PageInfoViewFactory::VIEW_ID_PAGE_INFO_SECURITY_DETAILS_LABEL));
  }

  views::LabelButton* reset_permissions_button() {
    return static_cast<views::LabelButton*>(bubble_delegate_->GetViewByID(
        PageInfoViewFactory::VIEW_ID_PAGE_INFO_RESET_PERMISSIONS_BUTTON));
  }

  PageInfoNavigationHandler* navigation_handler() {
    return navigation_handler_;
  }

  PageInfo* presenter() { return presenter_; }

  std::u16string GetWindowTitle() { return bubble_delegate_->GetWindowTitle(); }

  PermissionToggleRowView* GetPermissionToggleRowAt(int index) {
    return main_view()->toggle_rows_[index];
  }

  views::ToggleButton* GetToggleViewAt(int index) {
    return GetPermissionToggleRowAt(index)->toggle_button_;
  }

  views::Label* GetStateLabelAt(int index) {
    return GetPermissionToggleRowAt(index)->state_label_;
  }

  std::u16string_view GetCookiesSubpageTitle() {
    navigation_handler()->OpenCookiesPage();
    auto* title_label = bubble_delegate_->GetViewByID(
        PageInfoViewFactory::VIEW_ID_PAGE_INFO_SUBPAGE_TITLE);
    return static_cast<views::Label*>(title_label)->GetText();
  }

  // Returns the text shown on the view.
  std::u16string GetTextOnView(views::View* view) {
    EXPECT_TRUE(view);
    ui::AXNodeData data;
    view->GetViewAccessibility().GetAccessibleNodeData(&data);
    const std::string& name =
        data.GetStringAttribute(ax::mojom::StringAttribute::kName);
    return base::ASCIIToUTF16(name);
  }

  // Returns the number of cookies shown on the link or button to open the
  // collected cookies dialog. This should always be shown.
  std::u16string GetCookiesLinkText() {
    EXPECT_TRUE(cookie_button());
    ui::AXNodeData data;
    cookie_button()->GetViewAccessibility().GetAccessibleNodeData(&data);
    const std::string& name =
        data.GetStringAttribute(ax::mojom::StringAttribute::kName);
    return base::ASCIIToUTF16(name);
  }

  std::u16string_view GetSecurityInformationButtonText() {
    auto* button = bubble_delegate_->GetViewByID(
        PageInfoViewFactory::
            VIEW_ID_PAGE_INFO_LINK_OR_BUTTON_SECURITY_INFORMATION);
    return static_cast<RichHoverButton*>(button)->GetTitleText();
  }

  std::u16string_view GetSecuritySummaryText() {
    EXPECT_TRUE(security_summary_label());
    return static_cast<views::StyledLabel*>(security_summary_label())
        ->GetText();
  }

  std::u16string_view GetCookiesButtonTitleText() {
    auto* button = bubble_delegate_->GetViewByID(
        PageInfoViewFactory::VIEW_ID_PAGE_INFO_LINK_OR_BUTTON_COOKIES_SUBPAGE);
    return static_cast<RichHoverButton*>(button)->GetTitleText();
  }

  std::u16string_view GetPrivacyAndSiteDataButtonTitleText() {
    auto* button = bubble_delegate_->GetViewByID(
        PageInfoViewFactory::
            VIEW_ID_PAGE_INFO_LINK_OR_BUTTON_PRIVACY_SITE_DATA_SUBPAGE);
    return static_cast<RichHoverButton*>(button)->GetTitleText();
  }

  std::u16string_view GetPermissionLabelTextAt(int index) {
    return GetPermissionToggleRowAt(index)->row_view_->GetTitleForTesting();
  }

  bool GetPermissionToggleIsOnAt(int index) {
    auto* toggle = GetToggleViewAt(index);
    return toggle->GetIsOn();
  }

  void SimulateTogglingPermissionAt(int index) {
    auto* toggle = GetToggleViewAt(index);
    toggle->SetIsOn(!toggle->GetIsOn());
  }

  size_t GetPermissionsCount() const {
    const views::View* parent = permissions_view();
    size_t actual_count = parent ? parent->children().size() : 0;

    // Non-empty permission section has a reset all button
    // after all permission rows.
    if (actual_count) {
      --actual_count;
    }

    return actual_count;
  }

  // Simulates updating the number of blocked and allowed sites.
  void SetCookieInfo(const PageInfoUI::CookiesInfo& cookie_info) {
    presenter_->ui_for_testing()->SetCookieInfo(cookie_info);
  }

  // Simulates recreating the dialog with a new PermissionInfoList.
  // It ignores `source` field and assumes that user is the source. It's because
  // in the actual UI, permission's state can be changed only if the source is
  // user.
  void SetPermissionInfo(const PermissionInfoList& list) {
    for (const PageInfo::PermissionInfo& info : list) {
      presenter_->OnSitePermissionChanged(info.type, info.setting,
                                          info.requesting_origin,
                                          /*is_one_time=*/false);
    }
    CreateView();
  }

  std::u16string_view GetCertificateButtonSubtitleText() const {
    EXPECT_TRUE(certificate_button());
    return certificate_button()->GetSubtitleText();
  }

  const views::View::Views& GetChosenObjectChildren(int index = 0) {
    const views::View* parent = permissions_view();
    ChosenObjectView* object_view =
        static_cast<ChosenObjectView*>(parent->children()[index]);
    views::View* row_view = object_view->children()[0];
    return row_view->children();
  }

  views::BubbleDialogDelegateView* bubble_delegate() {
    return bubble_delegate_;
  }

  void WaitForBubbleClose() { run_loop_.Run(); }

 private:
  void OnPageInfoBubbleClosed(base::RepeatingCallback<void()> quit_closure,
                              views::Widget::ClosedReason closed_reason,
                              bool reload_prompt) {
    closed_reason_ = closed_reason;
    reload_prompt_ = reload_prompt;
    quit_closure.Run();
  }

  raw_ptr<views::BubbleDialogDelegateView, DanglingUntriaged> bubble_delegate_;
  raw_ptr<PageInfo, DanglingUntriaged> presenter_ = nullptr;

  raw_ptr<PageInfoNavigationHandler, DanglingUntriaged> navigation_handler_ =
      nullptr;

  // For recreating the view.
  gfx::NativeWindow parent_;
  raw_ptr<content::WebContents> web_contents_;
  base::RunLoop run_loop_;
  std::optional<bool> reload_prompt_;
  std::optional<views::Widget::ClosedReason> closed_reason_;
};

}  // namespace test

namespace {

using ::base::test::ParseJson;
using ::testing::_;
using ::testing::Return;

constexpr char kTestUserEmail[] = "user@example.com";

// Helper class that wraps a TestingProfile and a TestWebContents for a test
// harness. Inspired by RenderViewHostTestHarness, but doesn't use inheritance
// so the helper can be composed with other helpers in the test harness.
class ScopedWebContentsTestHelper {
 public:
  explicit ScopedWebContentsTestHelper(bool off_the_record)
      : testing_profile_manager_(TestingBrowserProcess::GetGlobal()) {
#if BUILDFLAG(IS_CHROMEOS)
    auto fake_user_manager = std::make_unique<ash::FakeChromeUserManager>();
    auto* fake_user_manager_ptr = fake_user_manager.get();
    scoped_user_manager_ = std::make_unique<user_manager::ScopedUserManager>(
        std::move(fake_user_manager));

    const GaiaId kTestUserGaiaId("1111111111");
    auto account_id =
        AccountId::FromUserEmailGaiaId(kTestUserEmail, kTestUserGaiaId);
    fake_user_manager_ptr->AddUserWithAffiliation(account_id,
                                                  /*is_affiliated=*/true);
    fake_user_manager_ptr->LoginUser(account_id);
#endif  // BUILDFLAG(IS_CHROMEOS)

    EXPECT_TRUE(testing_profile_manager_.SetUp());
    profile_ = testing_profile_manager_.CreateTestingProfile(
        kTestUserEmail, {TestingProfile::TestingFactory{
                            HistoryServiceFactory::GetInstance(),
                            HistoryServiceFactory::GetDefaultFactory()}});
    EXPECT_TRUE(profile_);

    if (off_the_record) {
      profile_ = profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
    }
    web_contents_ = factory_.CreateWebContents(profile_);
  }

  ScopedWebContentsTestHelper(const ScopedWebContentsTestHelper&) = delete;
  ScopedWebContentsTestHelper& operator=(const ScopedWebContentsTestHelper&) =
      delete;

  content::WebContents* web_contents() { return web_contents_; }
  Profile* profile() { return profile_; }
  TestingPrefServiceSimple* local_state() {
    return TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  }

 private:
  content::BrowserTaskEnvironment task_environment_;

#if BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<user_manager::ScopedUserManager> scoped_user_manager_;
#endif

  TestingProfileManager testing_profile_manager_;
  raw_ptr<Profile> profile_ = nullptr;
  content::TestWebContentsFactory factory_;
  raw_ptr<content::WebContents> web_contents_;  // Weak. Owned by factory_.
};

class PageInfoBubbleViewTest : public testing::Test {
 public:
  PageInfoBubbleViewTest() = default;
  PageInfoBubbleViewTest(const PageInfoBubbleViewTest& chip) = delete;
  PageInfoBubbleViewTest& operator=(const PageInfoBubbleViewTest& chip) =
      delete;

  // testing::Test:
  void SetUp() override {
    // Create after the global features to ensure that there are no
    // dangling pointers during teardown.
    CHECK(!web_contents_helper_);
    web_contents_helper_ =
        std::make_unique<ScopedWebContentsTestHelper>(off_the_record_);

    views_helper_ = std::make_unique<views::ScopedViewsTestHelper>(
        std::make_unique<ChromeTestViewsDelegate<>>());
    views::Widget::InitParams parent_params(
        views::Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET);
    parent_params.context = views_helper_->GetContext();
    parent_window_ = new views::Widget();
    parent_window_->Init(std::move(parent_params));

    mock_sentiment_service_ = static_cast<MockTrustSafetySentimentService*>(
        TrustSafetySentimentServiceFactory::GetInstance()
            ->SetTestingFactoryAndUse(
                web_contents_helper_->profile(),
                base::BindRepeating(&BuildMockTrustSafetySentimentService)));

    content::WebContents* web_contents = web_contents_helper_->web_contents();
    content_settings::PageSpecificContentSettings::CreateForWebContents(
        web_contents,
        std::make_unique<PageSpecificContentSettingsDelegate>(web_contents));
    api_ = std::make_unique<test::PageInfoBubbleViewTestApi>(
        parent_window_->GetNativeWindow(), web_contents);

    permissions::PermissionRecoverySuccessRateTracker::CreateForWebContents(
        web_contents);
  }

  void TearDown() override { parent_window_->CloseNow(); }

 protected:
  bool off_the_record_ = false;

  std::unique_ptr<ScopedWebContentsTestHelper> web_contents_helper_;
  std::unique_ptr<views::ScopedViewsTestHelper> views_helper_;
  raw_ptr<MockTrustSafetySentimentService> mock_sentiment_service_;

  raw_ptr<views::Widget, DanglingUntriaged> parent_window_ =
      nullptr;  // Weak. Owned by the NativeWidget.
  std::unique_ptr<test::PageInfoBubbleViewTestApi> api_;
};

views::Label* GetChosenObjectTitle(const views::View::Views& children) {
  views::View* labels_container = children[1];
  return static_cast<views::Label*>(labels_container->children()[0]);
}

views::Button* GetChosenObjectButton(const views::View::Views& children) {
  return static_cast<views::Button*>(children[2]);
}

views::Label* GetChosenObjectDescriptionLabel(
    const views::View::Views& children) {
  views::View* labels_container = children[1];
  return static_cast<views::Label*>(labels_container->children()[1]);
}

views::Label* FindLabelWithText(views::View* root, std::u16string_view text) {
  if (auto* label = views::AsViewClass<views::Label>(root);
      label && label->GetText() == text) {
    return label;
  }
  for (views::View* child : root->children()) {
    if (views::Label* match = FindLabelWithText(child, text)) {
      return match;
    }
  }
  return nullptr;
}

}  // namespace

TEST_F(PageInfoBubbleViewTest, NotificationPermissionRevokeUkm) {
  GURL origin_url = GURL(kUrl).DeprecatedGetOriginAsURL();
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  PermissionInfoList list(1);
  list.back().type = ContentSettingsType::NOTIFICATIONS;

  list.back().setting = CONTENT_SETTING_ALLOW;
  api_->SetPermissionInfo(list);

  list.back().setting = CONTENT_SETTING_BLOCK;
  api_->SetPermissionInfo(list);

  auto entries = ukm_recorder.GetEntriesByName("Permission");
  EXPECT_EQ(1u, entries.size());
  auto* entry = entries.front().get();

  ukm_recorder.ExpectEntrySourceHasUrl(entry, origin_url);
  EXPECT_EQ(*ukm_recorder.GetEntryMetric(entry, "Source"),
            static_cast<int64_t>(permissions::PermissionSourceUI::OIB));
  EXPECT_EQ(*ukm_recorder.GetEntryMetric(entry, "PermissionType"),
            content_settings_uma_util::ContentSettingTypeToHistogramValue(
                ContentSettingsType::NOTIFICATIONS));
  EXPECT_EQ(*ukm_recorder.GetEntryMetric(entry, "Action"),
            static_cast<int64_t>(permissions::PermissionAction::REVOKED));
}

// Test UI construction and reconstruction via
// PageInfoBubbleView::SetPermissionInfo().
TEST_F(PageInfoBubbleViewTest, SetPermissionInfo) {
  // Mock system-level location permission.
  system_permission_settings::ScopedSettingsForTesting system_location_settings(
      ContentSettingsType::GEOLOCATION, /*blocked=*/false);

  PermissionInfoList list(1);
  list.back().type = ContentSettingsType::GEOLOCATION;
  list.back().setting = CONTENT_SETTING_BLOCK;

  // Initially, no permissions are shown because they are all set to default.
  size_t num_expected_children = 0;
  EXPECT_EQ(num_expected_children, api_->GetPermissionsCount());
  EXPECT_FALSE(api_->reset_permissions_button());

  num_expected_children += list.size();
  list.back().setting = CONTENT_SETTING_ALLOW;
  api_->SetPermissionInfo(list);
  EXPECT_EQ(num_expected_children, api_->GetPermissionsCount());

  EXPECT_TRUE(api_->reset_permissions_button()->GetVisible());
  EXPECT_TRUE(api_->reset_permissions_button()->GetEnabled());
  EXPECT_EQ(u"Reset permission", api_->reset_permissions_button()->GetText());
  PermissionToggleRowView* toggle_view = api_->GetPermissionToggleRowAt(0);
  EXPECT_TRUE(toggle_view);

  // Verify labels match the settings on the PermissionInfoList.
  EXPECT_EQ(u"Location", api_->GetPermissionLabelTextAt(0));
  EXPECT_TRUE(api_->GetPermissionToggleIsOnAt(0));

  // Verify calling SetPermissionInfo() directly updates the UI.
  list.back().setting = CONTENT_SETTING_BLOCK;
  api_->SetPermissionInfo(list);
  EXPECT_FALSE(api_->GetPermissionToggleIsOnAt(0));

  // Simulate a user selection via the UI. Note this will also cover logic in
  // PageInfo to update the pref.
  api_->SimulateTogglingPermissionAt(0);
  EXPECT_EQ(num_expected_children, api_->GetPermissionsCount());
  EXPECT_TRUE(api_->GetPermissionToggleIsOnAt(0));

  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);
  views::test::ButtonTestApi(api_->reset_permissions_button())
      .NotifyClick(event);
  // After resetting permissions, button doesn't disappear but is disabled.
  EXPECT_TRUE(api_->reset_permissions_button()->GetVisible());
  EXPECT_FALSE(api_->reset_permissions_button()->GetEnabled());

  // In the ask state, the toggle is in the off state, indicating that
  // permission isn't granted.
  EXPECT_FALSE(api_->GetPermissionToggleIsOnAt(0));

  // However, since the setting is now default, recreating the dialog with
  // those settings should omit the permission from the UI.
  //
  // TODO(crbug.com/40570388): Reconcile the comment above with the fact
  // that |num_expected_children| is not, at this point, 0 and therefore the
  // permission is not being omitted from the UI.
  api_->SetPermissionInfo(list);
  EXPECT_EQ(num_expected_children, api_->GetPermissionsCount());
}

TEST_F(PageInfoBubbleViewTest, ResetEmbargoedPermission) {
  GURL url(kUrl);
  permissions::PermissionDecisionAutoBlocker* autoblocker =
      permissions::PermissionsClient::Get()->GetPermissionDecisionAutoBlocker(
          web_contents_helper_->profile());

  // Place under embargo for multiple dismissals.
  autoblocker->RecordDismissAndEmbargo(url, ContentSettingsType::NOTIFICATIONS,
                                       /*dismissed_prompt_was_quiet=*/false);
  autoblocker->RecordDismissAndEmbargo(url, ContentSettingsType::NOTIFICATIONS,
                                       /*dismissed_prompt_was_quiet=*/false);
  bool embargoed = autoblocker->RecordDismissAndEmbargo(
      url, ContentSettingsType::NOTIFICATIONS,
      /*dismissed_prompt_was_quiet=*/false);
  EXPECT_TRUE(embargoed);
  EXPECT_TRUE(
      autoblocker->IsEmbargoed(url, ContentSettingsType::NOTIFICATIONS));

  // Create the bubble.
  api_->CreateView();

  // Reset button should be enabled because Notifications is under embargo
  // (non-default state).
  EXPECT_TRUE(api_->reset_permissions_button()->GetEnabled());

  // Click the reset button.
  ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                       ui::EventTimeForNow(), 0, 0);
  views::test::ButtonTestApi(api_->reset_permissions_button())
      .NotifyClick(event);

  // The embargo should be cleared.
  EXPECT_FALSE(
      autoblocker->IsEmbargoed(url, ContentSettingsType::NOTIFICATIONS));
}

TEST_F(PageInfoBubbleViewTest, CheckToggleSettingForCapturedSurfaceControl) {
  PermissionInfoList list(1);
  list.back().type = ContentSettingsType::CAPTURED_SURFACE_CONTROL;
  api_->SetPermissionInfo(list);

  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SITE_SETTINGS_TYPE_CAPTURED_SURFACE_CONTROL_SHARED_TABS),
            api_->GetPermissionLabelTextAt(0));
  // Verifies that there is no toggle in the main page info.
  EXPECT_EQ(api_->GetToggleViewAt(0), nullptr);

  // Opens the submenu for Captured Surface Control permission.
  api_->navigation_handler()->OpenPermissionPage(
      ContentSettingsType::CAPTURED_SURFACE_CONTROL);
  ASSERT_GE(api_->current_view()->children().size(), 2u);
  auto* page_view = static_cast<PageInfoPermissionContentView*>(
      api_->current_view()->children()[1]);
  ASSERT_TRUE(page_view);
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SITE_SETTINGS_TYPE_CAPTURED_SURFACE_CONTROL_SUB_MENU),
            page_view->GetTitleForTesting()->GetText());
#endif
  // Verifies that there is a toggle in the permission page view.
  EXPECT_NE(page_view->GetToggleButtonForTesting(), nullptr);
}

class PageInfoBubbleViewOffTheRecordTest : public PageInfoBubbleViewTest {
 public:
  PageInfoBubbleViewOffTheRecordTest() { off_the_record_ = true; }
};

// Test resetting blocked in Incognito permission.
TEST_F(PageInfoBubbleViewOffTheRecordTest, ResetBlockedInIncognitoPermission) {
  // No sentiment service in incognito.
  EXPECT_FALSE(mock_sentiment_service_);

  PermissionInfoList list(1);
  list.back().type = ContentSettingsType::NOTIFICATIONS;
  list.back().setting = CONTENT_SETTING_BLOCK;

  // Initially, no permissions are shown because they are all set to default.
  size_t num_expected_children = 0;
  EXPECT_EQ(num_expected_children, api_->GetPermissionsCount());
  EXPECT_FALSE(api_->reset_permissions_button());

  num_expected_children = list.size();
  api_->SetPermissionInfo(list);
  EXPECT_EQ(num_expected_children, api_->GetPermissionsCount());

  // Because permission is autoblocked, no reset button initially is shown.
  EXPECT_FALSE(api_->reset_permissions_button()->GetVisible());
  EXPECT_FALSE(api_->reset_permissions_button()->GetEnabled());

  // Autoblocked permissions don't have toggles or state labels.
  EXPECT_FALSE(api_->GetToggleViewAt(0));
  EXPECT_FALSE(api_->GetStateLabelAt(0));

  // Verify labels match the settings on the PermissionInfoList.
  EXPECT_EQ(u"Notifications", api_->GetPermissionLabelTextAt(0));

  PageInfo::PermissionInfo window_management_permission;
  window_management_permission.type = ContentSettingsType::WINDOW_MANAGEMENT;
  window_management_permission.setting = CONTENT_SETTING_ALLOW;
  window_management_permission.default_setting = CONTENT_SETTING_ASK;
  list.push_back(window_management_permission);

  num_expected_children = list.size();
  api_->SetPermissionInfo(list);
  EXPECT_EQ(num_expected_children, api_->GetPermissionsCount());

  // Because a non-managed permission was added, reset button is visible and
  // enabled.
  EXPECT_TRUE(api_->reset_permissions_button()->GetVisible());
  EXPECT_TRUE(api_->reset_permissions_button()->GetEnabled());
  // Although there are only one resettable permission, multiple rows are
  // shown. Because of that use plural version of the "permission" word.
  EXPECT_EQ(u"Reset permissions", api_->reset_permissions_button()->GetText());

  // User managed permissions have toggles. |camera_permission| is allowed and
  // the toggle must be on.
  EXPECT_TRUE(api_->GetToggleViewAt(1));
  EXPECT_TRUE(api_->GetPermissionToggleIsOnAt(1));

  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);
  views::test::ButtonTestApi(api_->reset_permissions_button())
      .NotifyClick(event);
  // After resetting permissions, button doesn't disappear but is disabled.
  EXPECT_TRUE(api_->reset_permissions_button()->GetVisible());
  EXPECT_FALSE(api_->reset_permissions_button()->GetEnabled());

  // Show state label for user managed permission, indicating that permission
  // is in the default ask state now. Autoblocked permission doesn't change.
  EXPECT_FALSE(api_->GetStateLabelAt(0));
  EXPECT_EQ(u"Can ask to manage windows on all your displays",
            api_->GetStateLabelAt(1)->GetText());

  // In the ask state, the toggle is in the off state, indicating that
  // permission isn't granted.
  EXPECT_FALSE(api_->GetPermissionToggleIsOnAt(1));
}

// Test UI construction and reconstruction with USB devices.
TEST_F(PageInfoBubbleViewTest, SetPermissionInfoWithUsbDevice) {
  EXPECT_CALL(*mock_sentiment_service_, InteractedWithPageInfo);
  constexpr size_t kExpectedChildren = 0;
  EXPECT_EQ(kExpectedChildren, api_->GetPermissionsCount());

  const auto origin = url::Origin::Create(GURL(kUrl));

  // Connect the UsbChooserContext with FakeUsbDeviceManager.
  device::FakeUsbDeviceManager usb_device_manager;
  mojo::PendingRemote<device::mojom::UsbDeviceManager> usb_manager;
  usb_device_manager.AddReceiver(usb_manager.InitWithNewPipeAndPassReceiver());
  UsbChooserContext* store =
      UsbChooserContextFactory::GetForProfile(web_contents_helper_->profile());
  store->SetDeviceManagerForTesting(std::move(usb_manager));

  auto device_info = usb_device_manager.CreateAndAddDevice(
      0, 0, "Google", "Gizmo", "1234567890");
  store->GrantDevicePermission(origin, *device_info);

  PermissionInfoList list;
  api_->SetPermissionInfo(list);
  EXPECT_EQ(kExpectedChildren + 1, api_->GetPermissionsCount());

  const auto& chosen_object_children = api_->GetChosenObjectChildren();
  EXPECT_EQ(3u, chosen_object_children.size());

  views::Label* label = GetChosenObjectTitle(chosen_object_children);
  EXPECT_EQ(u"Gizmo", label->GetText());

  views::Button* button = GetChosenObjectButton(chosen_object_children);
  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);
  views::test::ButtonTestApi(button).NotifyClick(event);
  api_->SetPermissionInfo(list);
  EXPECT_EQ(kExpectedChildren, api_->GetPermissionsCount());
  EXPECT_FALSE(store->HasDevicePermission(origin, *device_info));
}

// Test resetting USB devices permission.
TEST_F(PageInfoBubbleViewTest, ResetPermissionInfoWithUsbDevice) {
  EXPECT_CALL(*mock_sentiment_service_, InteractedWithPageInfo).Times(2);

  constexpr size_t kExpectedChildren = 0;
  EXPECT_EQ(kExpectedChildren, api_->GetPermissionsCount());
  EXPECT_FALSE(api_->reset_permissions_button());

  const auto origin = url::Origin::Create(GURL(kUrl));

  // Connect the UsbChooserContext with FakeUsbDeviceManager.
  device::FakeUsbDeviceManager usb_device_manager;
  mojo::PendingRemote<device::mojom::UsbDeviceManager> usb_manager;
  usb_device_manager.AddReceiver(usb_manager.InitWithNewPipeAndPassReceiver());
  UsbChooserContext* store =
      UsbChooserContextFactory::GetForProfile(web_contents_helper_->profile());
  store->SetDeviceManagerForTesting(std::move(usb_manager));

  auto device_info = usb_device_manager.CreateAndAddDevice(
      0, 0, "Google", "Gizmo", "1234567890");
  store->GrantDevicePermission(origin, *device_info);

  PermissionInfoList list;
  api_->SetPermissionInfo(list);
  EXPECT_EQ(kExpectedChildren + 1, api_->GetPermissionsCount());
  EXPECT_TRUE(api_->reset_permissions_button()->GetVisible());
  EXPECT_TRUE(api_->reset_permissions_button()->GetEnabled());
  EXPECT_EQ(u"Reset permission", api_->reset_permissions_button()->GetText());

  const auto& chosen_object_children = api_->GetChosenObjectChildren();
  EXPECT_EQ(3u, chosen_object_children.size());

  views::Label* label = GetChosenObjectTitle(chosen_object_children);
  EXPECT_EQ(u"Gizmo", label->GetText());

  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);
  views::test::ButtonTestApi(api_->reset_permissions_button())
      .NotifyClick(event);
  api_->SetPermissionInfo(list);
  EXPECT_EQ(kExpectedChildren, api_->GetPermissionsCount());
  EXPECT_FALSE(api_->reset_permissions_button());
  EXPECT_FALSE(store->HasDevicePermission(origin, *device_info));
}

TEST_F(PageInfoBubbleViewTest, SetPermissionInfoWithBluetoothDevice) {
  base::test::ScopedFeatureList feature_list(
      features::kWebBluetoothNewPermissionsBackend);
  const auto origin = url::Origin::Create(GURL(kUrl));
  auto* context = BluetoothChooserContextFactory::GetForProfile(
      web_contents_helper_->profile());
  base::DictValue object;
  object.Set("device-address", "00:11:22:33:44:55");
  object.Set("name", "Malicious\nDevice\u202EName");
  object.Set("web-bluetooth-device-id",
             blink::WebBluetoothDeviceId::Create().str());
  object.Set("services", base::DictValue());
  object.Set("manufacturer-data", base::DictValue());
  context->GrantObjectPermission(origin, std::move(object));

  PermissionInfoList list;
  api_->SetPermissionInfo(list);
  const auto& chosen_object_children = api_->GetChosenObjectChildren();
  ASSERT_EQ(3u, chosen_object_children.size());
  EXPECT_EQ(u"\u2068Malicious Device\u202EName\u2069",
            GetChosenObjectTitle(chosen_object_children)->GetText());
}

namespace {

constexpr char kWebUsbPolicySetting[] = R"(
    [
      {
        "devices": [{ "vendor_id": 6353, "product_id": 5678 }],
        "urls": ["http://www.example.com"]
      }
    ])";

}  // namespace

// Test UI construction and reconstruction with policy USB devices.
TEST_F(PageInfoBubbleViewTest, SetPermissionInfoWithPolicyUsbDevices) {
  constexpr size_t kExpectedChildren = 0;
  EXPECT_EQ(kExpectedChildren, api_->GetPermissionsCount());

  const auto origin = url::Origin::Create(GURL(kUrl));

  // Add the policy setting to prefs.
  Profile* profile = web_contents_helper_->profile();
  profile->GetPrefs()->Set(prefs::kManagedWebUsbAllowDevicesForUrls,
                           ParseJson(kWebUsbPolicySetting));
  UsbChooserContext* store = UsbChooserContextFactory::GetForProfile(profile);

  auto objects = store->GetGrantedObjects(origin);
  EXPECT_EQ(objects.size(), 1u);

  PermissionInfoList list;
  api_->SetPermissionInfo(list);
  EXPECT_EQ(kExpectedChildren + 1, api_->GetPermissionsCount());

  const auto& chosen_object_children = api_->GetChosenObjectChildren();
  EXPECT_EQ(3u, chosen_object_children.size());

  views::Label* label = GetChosenObjectTitle(chosen_object_children);
  EXPECT_EQ(u"Unknown product 0x162E from Google Inc.", label->GetText());

  views::Button* button = GetChosenObjectButton(chosen_object_children);
  EXPECT_EQ(button->GetState(), views::Button::STATE_DISABLED);

  views::Label* desc_label =
      GetChosenObjectDescriptionLabel(chosen_object_children);
  EXPECT_EQ(u"USB device allowed by your administrator", desc_label->GetText());

  // Policy-only USB permissions cannot be reset, so the reset button must stay
  // hidden and disabled.
  EXPECT_FALSE(api_->reset_permissions_button()->GetVisible());
  EXPECT_FALSE(api_->reset_permissions_button()->GetEnabled());

  // Policy granted USB permissions should not be able to be deleted.
  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);
  views::test::ButtonTestApi(button).NotifyClick(event);
  api_->SetPermissionInfo(list);
  EXPECT_EQ(kExpectedChildren + 1, api_->GetPermissionsCount());
}

TEST_F(PageInfoBubbleViewTest,
       ResetPermissionsWithUserAndPolicyUsbDevicesDisablesResetButton) {
  EXPECT_CALL(*mock_sentiment_service_, InteractedWithPageInfo).Times(2);
  const auto origin = url::Origin::Create(GURL(kUrl));

  Profile* profile = web_contents_helper_->profile();
  profile->GetPrefs()->Set(prefs::kManagedWebUsbAllowDevicesForUrls,
                           ParseJson(kWebUsbPolicySetting));

  device::FakeUsbDeviceManager usb_device_manager;
  mojo::PendingRemote<device::mojom::UsbDeviceManager> device_manager;
  usb_device_manager.AddReceiver(
      device_manager.InitWithNewPipeAndPassReceiver());
  UsbChooserContext* store = UsbChooserContextFactory::GetForProfile(profile);
  store->SetDeviceManagerForTesting(std::move(device_manager));

  auto device_info = usb_device_manager.CreateAndAddDevice(
      0, 0, "Google", "Gizmo", "1234567890");
  store->GrantDevicePermission(origin, *device_info);

  PermissionInfoList list;
  api_->SetPermissionInfo(list);
  ASSERT_EQ(2u, api_->GetPermissionsCount());
  ASSERT_TRUE(api_->reset_permissions_button()->GetVisible());
  ASSERT_TRUE(api_->reset_permissions_button()->GetEnabled());
  EXPECT_EQ(u"Reset permissions", api_->reset_permissions_button()->GetText());

  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);
  views::test::ButtonTestApi(api_->reset_permissions_button())
      .NotifyClick(event);

  EXPECT_FALSE(store->HasDevicePermission(origin, *device_info));
  EXPECT_EQ(1u, store->GetGrantedObjects(origin).size());
  EXPECT_TRUE(api_->reset_permissions_button()->GetVisible());
  EXPECT_FALSE(api_->reset_permissions_button()->GetEnabled());
}

TEST_F(PageInfoBubbleViewTest, ResetPermissionsSkipsPolicyManagedRows) {
  EXPECT_CALL(*mock_sentiment_service_, InteractedWithPageInfo).Times(2);
  TestingProfile* profile =
      web_contents_helper_->profile()->AsTestingProfile();
  ASSERT_TRUE(profile);
  profile->GetTestingPrefService()->SetManagedPref(
      prefs::kManagedDefaultNotificationsSetting,
      base::Value(CONTENT_SETTING_BLOCK));

  HostContentSettingsMapFactory::GetForProfile(profile)
      ->SetContentSettingDefaultScope(GURL(kUrl), GURL(kUrl),
                                      ContentSettingsType::SOUND,
                                      CONTENT_SETTING_BLOCK);

  api_->CreateView();
  ASSERT_EQ(2u, api_->GetPermissionsCount());
  EXPECT_EQ(nullptr, api_->GetToggleViewAt(0));
  ASSERT_NE(nullptr, api_->GetToggleViewAt(1));
  EXPECT_FALSE(api_->GetPermissionToggleIsOnAt(1));
  ASSERT_TRUE(api_->reset_permissions_button()->GetVisible());
  ASSERT_TRUE(api_->reset_permissions_button()->GetEnabled());

  base::HistogramTester histograms;
  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);
  views::test::ButtonTestApi(api_->reset_permissions_button())
      .NotifyClick(event);

  EXPECT_TRUE(api_->GetPermissionToggleIsOnAt(1));
  EXPECT_FALSE(api_->reset_permissions_button()->GetEnabled());
  histograms.ExpectUniqueSample(
      "WebsiteSettings.OriginInfo.PermissionChanged",
      content_settings_uma_util::ContentSettingTypeToHistogramValue(
          ContentSettingsType::SOUND),
      1);

  api_->current_view()->GetWidget()->CloseNow();
  EXPECT_FALSE(api_->reload_prompt());
}

// Test UI construction and reconstruction with both user and policy USB
// devices.
TEST_F(PageInfoBubbleViewTest, SetPermissionInfoWithUserAndPolicyUsbDevices) {
  EXPECT_CALL(*mock_sentiment_service_, InteractedWithPageInfo);
  constexpr size_t kExpectedChildren = 0;
  EXPECT_EQ(kExpectedChildren, api_->GetPermissionsCount());

  const auto origin = url::Origin::Create(GURL(kUrl));

  // Add the policy setting to prefs.
  Profile* profile = web_contents_helper_->profile();
  profile->GetPrefs()->Set(prefs::kManagedWebUsbAllowDevicesForUrls,
                           ParseJson(kWebUsbPolicySetting));

  // Connect the UsbChooserContext with FakeUsbDeviceManager.
  device::FakeUsbDeviceManager usb_device_manager;
  mojo::PendingRemote<device::mojom::UsbDeviceManager> device_manager;
  usb_device_manager.AddReceiver(
      device_manager.InitWithNewPipeAndPassReceiver());
  UsbChooserContext* store = UsbChooserContextFactory::GetForProfile(profile);
  store->SetDeviceManagerForTesting(std::move(device_manager));

  auto device_info = usb_device_manager.CreateAndAddDevice(
      0, 0, "Google", "Gizmo", "1234567890");
  store->GrantDevicePermission(origin, *device_info);

  auto objects = store->GetGrantedObjects(origin);
  EXPECT_EQ(objects.size(), 2u);

  PermissionInfoList list;
  api_->SetPermissionInfo(list);
  EXPECT_EQ(kExpectedChildren + 2, api_->GetPermissionsCount());

  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);

  // The first object is the user granted permission for the "Gizmo" device.
  {
    const auto& chosen_object_children = api_->GetChosenObjectChildren();
    EXPECT_EQ(3u, chosen_object_children.size());

    views::Label* label = GetChosenObjectTitle(chosen_object_children);
    EXPECT_EQ(u"Gizmo", label->GetText());

    views::Button* button = GetChosenObjectButton(chosen_object_children);
    EXPECT_NE(button->GetState(), views::Button::STATE_DISABLED);

    views::Label* desc_label =
        GetChosenObjectDescriptionLabel(chosen_object_children);
    EXPECT_EQ(u"USB device", desc_label->GetText());

    views::test::ButtonTestApi(button).NotifyClick(event);
    api_->SetPermissionInfo(list);
    EXPECT_EQ(kExpectedChildren + 1, api_->GetPermissionsCount());
    EXPECT_FALSE(store->HasDevicePermission(origin, *device_info));
  }

  // The policy granted permission should now be the first child, since the user
  // permission was deleted.
  {
    const auto& chosen_object_children = api_->GetChosenObjectChildren();
    EXPECT_EQ(3u, chosen_object_children.size());

    views::Label* label = GetChosenObjectTitle(chosen_object_children);
    EXPECT_EQ(u"Unknown product 0x162E from Google Inc.", label->GetText());

    views::Button* button = GetChosenObjectButton(chosen_object_children);
    EXPECT_EQ(button->GetState(), views::Button::STATE_DISABLED);

    views::Label* desc_label =
        GetChosenObjectDescriptionLabel(chosen_object_children);
    EXPECT_EQ(u"USB device allowed by your administrator",
              desc_label->GetText());

    views::test::ButtonTestApi(button).NotifyClick(event);
    api_->SetPermissionInfo(list);
    EXPECT_EQ(kExpectedChildren + 1, api_->GetPermissionsCount());
  }
}

TEST_F(PageInfoBubbleViewTest, SetPermissionInfoForUsbGuard) {
  PermissionInfoList list(1);
  list.back().type = ContentSettingsType::USB_GUARD;
  list.back().setting = CONTENT_SETTING_ASK;

  // Initially, no permissions are shown because they are all set to default.
  size_t num_expected_children = 0;
  EXPECT_EQ(num_expected_children, api_->GetPermissionsCount());

  // Verify calling SetPermissionInfo() directly updates the UI.
  num_expected_children += list.size();
  list.back().setting = CONTENT_SETTING_BLOCK;
  api_->SetPermissionInfo(list);
  EXPECT_FALSE(api_->GetPermissionToggleIsOnAt(0));

  // Simulate a user selection via the UI. Note this will also cover logic in
  // PageInfo to update the pref.
  api_->SimulateTogglingPermissionAt(0);
  EXPECT_EQ(num_expected_children, api_->GetPermissionsCount());
  EXPECT_TRUE(api_->GetPermissionToggleIsOnAt(0));

  // However, since the setting is now default, recreating the dialog with
  // those settings should omit the permission from the UI.
  //
  // TODO(crbug.com/40570388): Reconcile the comment above with the fact
  // that |num_expected_children| is not, at this point, 0 and therefore the
  // permission is not being omitted from the UI.
  api_->SetPermissionInfo(list);
  EXPECT_EQ(num_expected_children, api_->GetPermissionsCount());
}

// Test UI construction and reconstruction with policy USB devices.
TEST_F(PageInfoBubbleViewTest, SetPermissionInfoWithPolicySerialPorts) {
  constexpr size_t kExpectedChildren = 0;
  EXPECT_EQ(kExpectedChildren, api_->GetPermissionsCount());

  // Add the policy setting to prefs.
  web_contents_helper_->local_state()->Set(
      prefs::kManagedSerialAllowUsbDevicesForUrls, ParseJson(R"([
               {
                 "devices": [{ "vendor_id": 6353, "product_id": 5678 }],
                 "urls": [ "http://www.example.com" ]
               }
             ])"));

  PermissionInfoList list;
  api_->SetPermissionInfo(list);
  EXPECT_EQ(kExpectedChildren + 1, api_->GetPermissionsCount());

  const auto& chosen_object_children = api_->GetChosenObjectChildren();
  EXPECT_EQ(3u, chosen_object_children.size());

  views::Label* label = GetChosenObjectTitle(chosen_object_children);
  EXPECT_EQ(u"USB device from Google Inc. (product 162E)", label->GetText());

  views::Button* button = GetChosenObjectButton(chosen_object_children);
  EXPECT_EQ(button->GetState(), views::Button::STATE_DISABLED);

  views::Label* desc_label =
      GetChosenObjectDescriptionLabel(chosen_object_children);
  EXPECT_EQ(u"Serial port allowed by your administrator",
            desc_label->GetText());

  // Policy granted serial port permissions should not be able to be deleted.
  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);
  views::test::ButtonTestApi(button).NotifyClick(event);
  api_->SetPermissionInfo(list);
  EXPECT_EQ(kExpectedChildren + 1, api_->GetPermissionsCount());
}

// Test that updating the number of cookies used by the current page doesn't add
// any extra views to Page Info.
TEST_F(PageInfoBubbleViewTest, UpdatingSiteDataRetainsLayout) {
#if BUILDFLAG(IS_WIN) && BUILDFLAG(ENABLE_VR)
  size_t kExpectedChildren = 6;
#else
  size_t kExpectedChildren = 5;
#endif
  if (page_info::IsAboutThisSiteFeatureEnabled(
          g_browser_process->GetApplicationLocale())) {
    ++kExpectedChildren;
  }

  EXPECT_EQ(kExpectedChildren, api_->current_view()->children().size());

  // Create a fake cookies info.
  PageInfoUI::CookiesInfo cookies;
  cookies.allowed_sites_count = 10;
  cookies.enforcement = CookieControlsEnforcement::kNoEnforcement;

  // Update the cookies info.
  api_->SetCookieInfo(cookies);

  EXPECT_EQ(kExpectedChildren, api_->current_view()->children().size());
}

// Tests opening the bubble between navigation start and finish. The bubble
// should be updated to reflect the secure state after the navigation commits.
TEST_F(PageInfoBubbleViewTest, OpenPageInfoBubbleAfterNavigationStart) {
  std::unique_ptr<content::NavigationSimulator> navigation =
      content::NavigationSimulator::CreateRendererInitiated(
          GURL(kSecureUrl),
          web_contents_helper_->web_contents()->GetPrimaryMainFrame());
  navigation->Start();
  api_->CreateView();
  EXPECT_EQ(kHostname, api_->GetWindowTitle());
  EXPECT_FALSE(api_->certificate_button());
  EXPECT_TRUE(api_->security_details_label());
  EXPECT_EQ(api_->GetSecuritySummaryText(),
            l10n_util::GetStringUTF16(IDS_PAGE_INFO_NOT_SECURE_SUMMARY));

  // Set up a test SSLInfo so that Page Info sees the connection as secure.
  uint16_t cipher_suite = 0xc02f;  // TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256
  int connection_status = 0;
  net::SSLConnectionStatusSetCipherSuite(cipher_suite, &connection_status);
  net::SSLConnectionStatusSetVersion(net::SSL_CONNECTION_VERSION_TLS1_2,
                                     &connection_status);
  net::SSLInfo ssl_info;
  ssl_info.connection_status = connection_status;
  ssl_info.cert =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  ASSERT_TRUE(ssl_info.cert);

  navigation->SetSSLInfo(ssl_info);

  navigation->Commit();
  // In page info v2, in secure state description and learn more link aren't
  // shown on the main page.
  EXPECT_EQ(kHostname, api_->GetWindowTitle());
  EXPECT_FALSE(api_->security_details_label());
  EXPECT_EQ(api_->GetSecurityInformationButtonText(),
            l10n_util::GetStringUTF16(IDS_PAGE_INFO_SECURE_SUMMARY));

  api_->navigation_handler()->OpenSecurityPage();
  EXPECT_TRUE(api_->security_details_label());
}

TEST_F(PageInfoBubbleViewTest, EnsureCloseCallback) {
  api_->current_view()->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked);
  api_->WaitForBubbleClose();
  EXPECT_EQ(false, api_->reload_prompt());
  EXPECT_EQ(views::Widget::ClosedReason::kCloseButtonClicked,
            api_->closed_reason());
}

TEST_F(PageInfoBubbleViewTest, CheckHeaderInteractions) {
  // Confirm that interactions with the header tips are reported to the
  // sentiment service correctly.
  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);
  // Navigating to the security page constitutes an interaction.
  EXPECT_CALL(*mock_sentiment_service_, InteractedWithPageInfo).Times(3);
  api_->navigation_handler()->OpenSecurityPage();
  auto* page_view = static_cast<PageInfoSecurityContentView*>(
      api_->current_view()->children()[1]);
  page_view->SecurityDetailsClicked(event);
  page_view->ResetDecisionsClicked();
}

TEST_F(PageInfoBubbleViewTest, CertificateButtonShowsEvCertDetails) {
  std::unique_ptr<content::NavigationSimulator> navigation =
      content::NavigationSimulator::CreateRendererInitiated(
          GURL(kSecureUrl),
          web_contents_helper_->web_contents()->GetPrimaryMainFrame());
  navigation->Start();
  api_->CreateView();

  // Set up a test SSLInfo so that Page Info sees the connection as secure and
  // using an EV certificate.
  uint16_t cipher_suite = 0xc02f;  // TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256
  int connection_status = 0;
  net::SSLConnectionStatusSetCipherSuite(cipher_suite, &connection_status);
  net::SSLConnectionStatusSetVersion(net::SSL_CONNECTION_VERSION_TLS1_2,
                                     &connection_status);
  net::SSLInfo ssl_info;
  ssl_info.connection_status = connection_status;
  ssl_info.cert =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ev_test.pem");
  ASSERT_TRUE(ssl_info.cert);
  ssl_info.cert_status = net::CERT_STATUS_IS_EV;

  navigation->SetSSLInfo(ssl_info);

  navigation->Commit();
  // In page info v2, in secure state certificate button isn't shown on the
  // main page.
  EXPECT_EQ(kHostname, api_->GetWindowTitle());
  EXPECT_FALSE(api_->certificate_button());
  EXPECT_FALSE(api_->security_summary_label());
  EXPECT_EQ(api_->GetSecurityInformationButtonText(),
            l10n_util::GetStringUTF16(IDS_PAGE_INFO_SECURE_SUMMARY));

  api_->navigation_handler()->OpenSecurityPage();
  EXPECT_TRUE(api_->certificate_button());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_PAGE_INFO_SECURE_SUMMARY),
            api_->GetSecuritySummaryText());

  // The certificate button subtitle should show the EV certificate organization
  // name and country of incorporation.
  EXPECT_EQ(l10n_util::GetStringFUTF16(
                IDS_PAGE_INFO_SECURITY_TAB_SECURE_IDENTITY_EV_VERIFIED,
                u"Test Org", u"US"),
            api_->GetCertificateButtonSubtitleText());
}

// Regression test for crbug.com/40683846. Test cert includes country and state
// but not locality.
TEST_F(PageInfoBubbleViewTest, EvDetailsShowForCertWithStateButNoLocality) {
  std::unique_ptr<content::NavigationSimulator> navigation =
      content::NavigationSimulator::CreateRendererInitiated(
          GURL(kSecureUrl),
          web_contents_helper_->web_contents()->GetPrimaryMainFrame());
  navigation->Start();
  api_->CreateView();

  // Set up a test SSLInfo so that Page Info sees the connection as secure and
  // using an EV certificate.
  uint16_t cipher_suite = 0xc02f;  // TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256
  int connection_status = 0;
  net::SSLConnectionStatusSetCipherSuite(cipher_suite, &connection_status);
  net::SSLConnectionStatusSetVersion(net::SSL_CONNECTION_VERSION_TLS1_2,
                                     &connection_status);
  net::SSLInfo ssl_info;
  ssl_info.connection_status = connection_status;
  ssl_info.cert = net::ImportCertFromFile(net::GetTestCertsDirectory(),
                                          "ev_test_state_only.pem");
  ASSERT_TRUE(ssl_info.cert);

  ssl_info.cert_status = net::CERT_STATUS_IS_EV;

  navigation->SetSSLInfo(ssl_info);

  navigation->Commit();
  // In page info v2, in secure state certificate button isn't shown on the
  // main page.
  EXPECT_EQ(kHostname, api_->GetWindowTitle());
  EXPECT_FALSE(api_->certificate_button());
  EXPECT_FALSE(api_->security_summary_label());
  EXPECT_EQ(api_->GetSecurityInformationButtonText(),
            l10n_util::GetStringUTF16(IDS_PAGE_INFO_SECURE_SUMMARY));

  api_->navigation_handler()->OpenSecurityPage();
  EXPECT_TRUE(api_->certificate_button());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_PAGE_INFO_SECURE_SUMMARY),
            api_->GetSecuritySummaryText());

  // The certificate button subtitle should show the EV certificate organization
  // name and country of incorporation.
  EXPECT_EQ(l10n_util::GetStringFUTF16(
                IDS_PAGE_INFO_SECURITY_TAB_SECURE_IDENTITY_EV_VERIFIED,
                u"Test Org", u"US"),
            api_->GetCertificateButtonSubtitleText());
}

class PageInfoBubbleViewCookiesSubpageTitleTest
    : public PageInfoBubbleViewTest,
      public testing::WithParamInterface<testing::tuple<CookieControlsState,
                                                        /*is_otr*/ bool>> {
 public:
  PageInfoBubbleViewCookiesSubpageTitleTest() {
    off_the_record_ = testing::get<1>(GetParam());
  }
};

TEST_P(PageInfoBubbleViewCookiesSubpageTitleTest,
       DisplaysCookiesAndSiteDataTitle) {
  PageInfoUI::CookiesInfo cookie_info;
  cookie_info.controls_state = testing::get<0>(GetParam());
  api_->SetCookieInfo(cookie_info);
  EXPECT_EQ(api_->GetCookiesSubpageTitle(),
            l10n_util::GetStringUTF16(IDS_PAGE_INFO_COOKIES_HEADER));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PageInfoBubbleViewCookiesSubpageTitleTest,
    testing::Combine(testing::Values(CookieControlsState::kAllowed3pc,
                                     CookieControlsState::kBlocked3pc),
                     /*is_otr*/ testing::Bool()));

class PageInfoBubbleViewAutoPipTest : public PageInfoBubbleViewTest {
 public:
  PageInfoBubbleViewAutoPipTest() {
    feature_list_.InitAndEnableFeature(
        media::kAutoPictureInPicturePageInfoDetails);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(PageInfoBubbleViewAutoPipTest, CheckSubpageForAutoPictureInPicture) {
  // Set auto-pip permission to be allowed, so it shows up.
  HostContentSettingsMapFactory::GetForProfile(web_contents_helper_->profile())
      ->SetContentSettingDefaultScope(
          GURL(kUrl), GURL(kUrl), ContentSettingsType::AUTO_PICTURE_IN_PICTURE,
          CONTENT_SETTING_ALLOW);

  // Recreate the view to display the permission.
  api_->CreateView();

  // Verify label matches the auto auto-pip setting.
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SITE_SETTINGS_TYPE_AUTO_PICTURE_IN_PICTURE),
      api_->GetPermissionLabelTextAt(0));

  // Verify the permission toggle row for auto-pip exists.
  PermissionToggleRowView* pip_toggle_row = api_->GetPermissionToggleRowAt(0);
  ASSERT_TRUE(pip_toggle_row);

  // Open the subpage for the auto-pip permission.
  api_->navigation_handler()->OpenPermissionPage(
      ContentSettingsType::AUTO_PICTURE_IN_PICTURE);
  ASSERT_GE(api_->current_view()->children().size(), 2u);
  auto* page_view = static_cast<PageInfoPermissionContentView*>(
      api_->current_view()->children()[1]);
  ASSERT_TRUE(page_view);

  EXPECT_NE(page_view->GetToggleButtonForTesting(), nullptr);
}

namespace {

class MockPageInfoUiDelegate : public PageInfoUiDelegate {
 public:
#if !BUILDFLAG(IS_ANDROID)
  MOCK_METHOD(bool, IsBlockAutoPlayEnabled, (), (override));
  MOCK_METHOD(bool, IsMultipleTabsOpen, (), (override));
  MOCK_METHOD(void, OpenSiteSettingsFileSystem, (), (override));
#endif
  MOCK_METHOD(content::PermissionResult,
              GetPermissionResult,
              (blink::PermissionType permission),
              (override));
  MOCK_METHOD(std::optional<content::PermissionResult>,
              GetEmbargoResult,
              (ContentSettingsType type),
              (override));
  MOCK_METHOD(void,
              GetMerchantTrustInfo,
              (page_info::MerchantDataCallback callback),
              (override));
};

class PageInfoUIAutoBlockedToUIStringTest : public testing::Test {
 public:
  PageInfoUIAutoBlockedToUIStringTest() = default;
};

}  // namespace

TEST_F(PageInfoUIAutoBlockedToUIStringTest, PermissionAutoBlockedToUIString) {
  content_settings::ContentSettingsRegistry::GetInstance();
  MockPageInfoUiDelegate delegate;
  PageInfo::PermissionInfo permission;
  permission.type = ContentSettingsType::GEOLOCATION;

  // 1. Returns empty string when permission.setting is not set.
  permission.setting = std::nullopt;
  EXPECT_EQ(std::u16string(),
            PageInfoUI::PermissionAutoBlockedToUIString(&delegate, permission));

  // 2. Returns empty string when permission.setting is already blocked.
  permission.setting = CONTENT_SETTING_BLOCK;
  EXPECT_EQ(std::u16string(),
            PageInfoUI::PermissionAutoBlockedToUIString(&delegate, permission));

  // 3. Returns empty string if auto-blocker is disabled for the type.
  // ContentSettingsType::COOKIES is not a permission type and thus doesn't
  // support auto-blocking.
  permission.type = ContentSettingsType::COOKIES;
  permission.setting = CONTENT_SETTING_ASK;
  EXPECT_EQ(std::u16string(),
            PageInfoUI::PermissionAutoBlockedToUIString(&delegate, permission));

  // 4. Returns blocked string for standard permission with multiple dismissals.
  permission.type = ContentSettingsType::GEOLOCATION;
  EXPECT_CALL(delegate, GetPermissionResult(blink::PermissionType::GEOLOCATION))
      .WillOnce(Return(content::PermissionResult(
          content::PermissionStatus::ASK,
          content::PermissionStatusSource::MULTIPLE_DISMISSALS)));
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_PAGE_INFO_PERMISSION_AUTOMATICALLY_BLOCKED),
      PageInfoUI::PermissionAutoBlockedToUIString(&delegate, permission));

  // 5. Returns blocked string for standard permission with multiple ignores.
  EXPECT_CALL(delegate, GetPermissionResult(blink::PermissionType::GEOLOCATION))
      .WillOnce(Return(content::PermissionResult(
          content::PermissionStatus::ASK,
          content::PermissionStatusSource::MULTIPLE_IGNORES)));
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_PAGE_INFO_PERMISSION_AUTOMATICALLY_BLOCKED),
      PageInfoUI::PermissionAutoBlockedToUIString(&delegate, permission));

  // 6. Returns blocked string for Federated Identity API with embargo.
  permission.type = ContentSettingsType::FEDERATED_IDENTITY_API;
  EXPECT_CALL(delegate,
              GetEmbargoResult(ContentSettingsType::FEDERATED_IDENTITY_API))
      .WillOnce(Return(content::PermissionResult(
          content::PermissionStatus::ASK,
          content::PermissionStatusSource::MULTIPLE_DISMISSALS)));
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_PAGE_INFO_PERMISSION_AUTOMATICALLY_BLOCKED),
      PageInfoUI::PermissionAutoBlockedToUIString(&delegate, permission));

  // 7. Returns empty string for other sources.
  permission.type = ContentSettingsType::GEOLOCATION;
  EXPECT_CALL(delegate, GetPermissionResult(blink::PermissionType::GEOLOCATION))
      .WillOnce(Return(content::PermissionResult(
          content::PermissionStatus::ASK,
          content::PermissionStatusSource::UNSPECIFIED)));
  EXPECT_EQ(std::u16string(),
            PageInfoUI::PermissionAutoBlockedToUIString(&delegate, permission));
}

TEST_F(PageInfoBubbleViewTest, SeeExtensionsButton) {
  // By default, the button is not present.
  EXPECT_EQ(nullptr, api_->see_extensions_button());

  // When a see extensions callback is set, the button is present.
  api_->CreateView(base::DoNothing());
  EXPECT_NE(nullptr, api_->see_extensions_button());
}

TEST_F(PageInfoBubbleViewTest, SeeExtensionsButtonClick) {
  base::MockRepeatingCallback<void()> callback;
  api_->CreateView(callback.Get());
  auto* button = static_cast<views::Button*>(api_->see_extensions_button());
  ASSERT_NE(nullptr, button);

  EXPECT_CALL(callback, Run()).Times(1);

  ui::MouseEvent click_event(
      ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
      base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  button->OnMousePressed(click_event);
  button->OnMouseReleased(click_event);
}

// Regression test for crbug.com/393077432. The main view's height calculation
// must respect the width constraint rather than its unconstrained content
// width, ensuring the bubble dialog's height matches its content without
// trailing blank space.
TEST_F(PageInfoBubbleViewTest, BubbleHeightMatchesContentHeightForLongUrl) {
  const GURL long_url(
      "https://www.example-long-domain-name-that-wraps-lines-in-page-info-"
      "dialog.com/store/products/item?param=12345");
  api_->CreateView(base::RepeatingClosure(), long_url);

  PageInfoMainView* main_view = api_->main_view();
  ASSERT_NE(nullptr, main_view);

  PageInfoUI::IdentityInfo identity;
  identity.identity_status = PageInfo::SITE_IDENTITY_STATUS_CERT;
  identity.connection_status = PageInfo::SITE_CONNECTION_STATUS_ENCRYPTED;
  main_view->SetIdentityInfo(identity);

  // Unconstrained width should exclude the header view (and be less than
  // kMinBubbleWidth).
  const int min_width = PageInfoViewFactory::kMinBubbleWidth;
  EXPECT_LT(main_view->GetPreferredSize({}).width(), min_width);

  // Main view calculated height for min bubble width matches its layout
  // manager.
  EXPECT_EQ(main_view->GetHeightForWidth(min_width),
            main_view->GetLayoutManager()->GetPreferredHeightForWidth(
                main_view, min_width));

  // Bubble width is clamped to kMinBubbleWidth,
  // and bubble height matches content height (no extra blank vertical space).
  const gfx::Size bubble_size = api_->bubble_delegate()->GetPreferredSize({});
  EXPECT_EQ(bubble_size.width(), min_width);
  EXPECT_EQ(bubble_size.height(),
            main_view->GetLayoutManager()->GetPreferredHeightForWidth(
                main_view, bubble_size.width()));
}

TEST_F(PageInfoBubbleViewTest, DynamicSizingSupportsWideContent) {
  const GURL url("https://example.com");
  api_->CreateView(base::RepeatingClosure(), url);

  PageInfoMainView* main_view = api_->main_view();
  ASSERT_NE(nullptr, main_view);

  PageInfoUI::IdentityInfo identity;
  identity.identity_status = PageInfo::SITE_IDENTITY_STATUS_CERT;
  identity.connection_status = PageInfo::SITE_CONNECTION_STATUS_ENCRYPTED;
  main_view->SetIdentityInfo(identity);

  // Bubble width defaults to kMinBubbleWidth (320px).
  EXPECT_EQ(PageInfoViewFactory::kMinBubbleWidth,
            api_->bubble_delegate()->GetPreferredSize({}).width());

  // Add a wide child view (450px) to simulate wider content.
  constexpr int kWideChildWidth = 450;
  main_view->AddChildView(
      std::make_unique<views::StaticSizedView>(gfx::Size(kWideChildWidth, 30)));

  // Dialog preferred width should dynamically expand to accommodate wide
  // content.
  const gfx::Size bubble_size = api_->bubble_delegate()->GetPreferredSize({});
  EXPECT_EQ(kWideChildWidth, bubble_size.width());

  // And the calculated height should match the layout's preferred height at
  // this width.
  const int content_height =
      main_view->GetLayoutManager()->GetPreferredHeightForWidth(
          main_view, kWideChildWidth);
  EXPECT_EQ(bubble_size.height(), content_height);
}

TEST_F(PageInfoBubbleViewTest, BubbleWidthClampedToMaxBubbleWidth) {
  const GURL url("https://example.com");
  api_->CreateView(base::RepeatingClosure(), url);

  views::View* main_view = api_->current_view();
  ASSERT_NE(nullptr, main_view);

  // Add an extraordinarily wide child view (1200px) exceeding kMaxBubbleWidth
  // (1000px).
  constexpr int kExtraWideChildWidth = 1200;
  main_view->AddChildView(std::make_unique<views::StaticSizedView>(
      gfx::Size(kExtraWideChildWidth, 30)));

  // Dialog preferred width should be clamped to kMaxBubbleWidth (1000px).
  const gfx::Size bubble_size = api_->bubble_delegate()->GetPreferredSize({});
  EXPECT_EQ(PageInfoViewFactory::kMaxBubbleWidth, bubble_size.width());

  // Layout height should be computed at kMaxBubbleWidth.
  const int content_height =
      main_view->GetLayoutManager()->GetPreferredHeightForWidth(
          main_view, PageInfoViewFactory::kMaxBubbleWidth);
  EXPECT_EQ(bubble_size.height(), content_height);
}

TEST_F(PageInfoBubbleViewTest, SubpageHeightMatchesContentForLongUrl) {
  const GURL long_url(
      "https://www.example-store-reviews-long-domain-name.com/store/products/"
      "item?param=12345");
  api_->CreateView(base::RepeatingClosure(), long_url);

  // Open the security subpage.
  api_->navigation_handler()->OpenSecurityPage();

  views::View* subpage_view = api_->current_view();
  ASSERT_NE(nullptr, subpage_view);

  const gfx::Size bubble_size = api_->bubble_delegate()->GetPreferredSize({});
  const int expected_height =
      subpage_view->GetLayoutManager()->GetPreferredHeightForWidth(
          subpage_view, bubble_size.width());

  EXPECT_EQ(bubble_size.height(), expected_height);
}

TEST_F(PageInfoBubbleViewTest,
       MainViewPreferredWidthIgnoresHeaderAndHiddenViews) {
  const GURL long_url(
      "https://"
      "www.example-very-long-domain-name-exceeding-any-reasonable-width.com/"
      "path/to/resource?param=12345678901234567890");
  api_->CreateView(base::RepeatingClosure(), long_url);

  PageInfoMainView* main_view = api_->main_view();
  ASSERT_NE(nullptr, main_view);

  PageInfoUI::IdentityInfo identity;
  identity.identity_status = PageInfo::SITE_IDENTITY_STATUS_CERT;
  identity.connection_status = PageInfo::SITE_CONNECTION_STATUS_ENCRYPTED;
  main_view->SetIdentityInfo(identity);

  // Natural content width must only reflect visible non-header children (<
  // 320px).
  const int natural_width = main_view->GetPreferredSize({}).width();
  EXPECT_LT(natural_width, PageInfoViewFactory::kMinBubbleWidth);

  // Adding a wide child view (600px) that is hidden should NOT expand natural
  // width.
  auto* hidden_view = main_view->AddChildView(
      std::make_unique<views::StaticSizedView>(gfx::Size(600, 30)));
  hidden_view->SetVisible(false);
  EXPECT_EQ(natural_width, main_view->GetPreferredSize({}).width());

  // Making it visible should expand natural width.
  hidden_view->SetVisible(true);
  EXPECT_EQ(600, main_view->GetPreferredSize({}).width());
}

TEST_F(PageInfoBubbleViewTest, DialogResizesWhenNavigatingToSubpageAndBack) {
  api_->CreateView();

  const gfx::Size main_page_size =
      api_->bubble_delegate()->GetPreferredSize({});

  // Navigate to security subpage.
  api_->navigation_handler()->OpenSecurityPage();
  const gfx::Size security_page_size =
      api_->bubble_delegate()->GetPreferredSize({});

  // Both should respect kMinBubbleWidth.
  EXPECT_GE(main_page_size.width(), PageInfoViewFactory::kMinBubbleWidth);
  EXPECT_GE(security_page_size.width(), PageInfoViewFactory::kMinBubbleWidth);
  // Different pages have different content heights.
  EXPECT_NE(main_page_size.height(), security_page_size.height());

  // Navigate back to main page.
  api_->navigation_handler()->OpenMainPage(base::DoNothing());
  const gfx::Size restored_size = api_->bubble_delegate()->GetPreferredSize({});
  EXPECT_EQ(main_page_size, restored_size);
}

namespace {

class MockMerchantTrustService : public page_info::MerchantTrustService {
 public:
  MockMerchantTrustService()
      : MerchantTrustService(nullptr, nullptr, false, nullptr) {}
  MOCK_METHOD(void,
              GetMerchantTrustInfo,
              (const GURL&, page_info::MerchantDataCallback),
              (const, override));
  MOCK_METHOD(void,
              RecordMerchantTrustInteraction,
              (const GURL&, page_info::MerchantTrustInteraction),
              (const, override));
};

std::unique_ptr<KeyedService> BuildMockMerchantTrustService(
    content::BrowserContext* context) {
  return std::make_unique<testing::NiceMock<MockMerchantTrustService>>();
}

}  // namespace

// Regression test for crbug.com/573528668: closing the Merchant Trust subpage
// before an asynchronous GetMerchantTrustInfo callback completes must not cause
// a dangling pointer / use-after-free in PageInfoMerchantTrustController.
TEST_F(PageInfoBubbleViewTest,
       MerchantTrustControllerDestroyedBeforeCallbackCompletes) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      page_info::kMerchantTrust,
      {{page_info::kMerchantTrustForceShowUIForTestingName, "true"}});
  auto* mock_service = static_cast<MockMerchantTrustService*>(
      MerchantTrustServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          web_contents_helper_->profile(),
          base::BindRepeating(&BuildMockMerchantTrustService)));

  api_->CreateView();

  page_info::MerchantDataCallback pending_callback;
  EXPECT_CALL(*mock_service, GetMerchantTrustInfo(_, _))
      .WillOnce(
          [&](const GURL& url, page_info::MerchantDataCallback callback) {
            pending_callback = std::move(callback);
          });

  // Open the Merchant Trust subpage, which creates
  // PageInfoMerchantTrustController and initiates the async fetch.
  api_->navigation_handler()->OpenMerchantTrustPage();
  ASSERT_TRUE(pending_callback);

  // Navigate back to the main page, destroying PageInfoMerchantTrustContentView
  // and PageInfoMerchantTrustController while `pending_callback` is still
  // in flight.
  api_->navigation_handler()->OpenMainPage(base::DoNothing());

  // Running the callback after the controller is destroyed should safely no-op.
  page_info::MerchantData merchant_data;
  merchant_data.star_rating = 4.5;
  merchant_data.count_rating = 100;
  merchant_data.page_url = GURL("https://reviews.example.com");
  merchant_data.reviews_summary = "Great store";
  std::move(pending_callback).Run(GURL(kUrl), merchant_data);
}

TEST_F(PageInfoBubbleViewTest,
       ResetPermissionInfoAfterDeletingOneOfTwoUsbDevices) {
  const auto origin = url::Origin::Create(GURL(kUrl));

  device::FakeUsbDeviceManager usb_device_manager;
  mojo::PendingRemote<device::mojom::UsbDeviceManager> usb_manager;
  usb_device_manager.AddReceiver(usb_manager.InitWithNewPipeAndPassReceiver());
  UsbChooserContext* store =
      UsbChooserContextFactory::GetForProfile(web_contents_helper_->profile());
  store->SetDeviceManagerForTesting(std::move(usb_manager));

  auto device1 = usb_device_manager.CreateAndAddDevice(
      0, 0, "Google", "Gizmo 1", "1234567890");
  auto device2 = usb_device_manager.CreateAndAddDevice(
      0, 0, "Google", "Gizmo 2", "0987654321");
  store->GrantDevicePermission(origin, *device1);
  store->GrantDevicePermission(origin, *device2);

  PermissionInfoList list;
  api_->SetPermissionInfo(list);
  ASSERT_EQ(2u, api_->GetPermissionsCount());

  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);

  // Delete the second row via its delete button. This hides the second row
  // while keeping the permissions section open for the remaining device.
  views::Button* delete_button_2 =
      GetChosenObjectButton(api_->GetChosenObjectChildren(1));
  views::test::ButtonTestApi(delete_button_2).NotifyClick(event);
  EXPECT_FALSE(store->HasDevicePermission(origin, *device1));
  EXPECT_TRUE(store->HasDevicePermission(origin, *device2));
  ASSERT_NE(nullptr, api_->reset_permissions_button());

  // Now click the reset permissions button. Revoking the remaining device
  // causes SetPermissionInfo({}, {}) to synchronously destroy all child views
  // in permissions_view_; the reset loop must not access the freed second row.
  views::test::ButtonTestApi(api_->reset_permissions_button())
      .NotifyClick(event);
  EXPECT_FALSE(store->HasDevicePermission(origin, *device2));
  EXPECT_EQ(0u, api_->GetPermissionsCount());
  EXPECT_EQ(nullptr, api_->reset_permissions_button());
}

TEST_F(PageInfoBubbleViewTest,
       UpdatePermissionsAfterDeletingLastChosenObjectInPlace) {
  const auto origin = url::Origin::Create(GURL(kUrl));

  device::FakeUsbDeviceManager usb_device_manager;
  mojo::PendingRemote<device::mojom::UsbDeviceManager> usb_manager;
  usb_device_manager.AddReceiver(usb_manager.InitWithNewPipeAndPassReceiver());
  UsbChooserContext* store =
      UsbChooserContextFactory::GetForProfile(web_contents_helper_->profile());
  store->SetDeviceManagerForTesting(std::move(usb_manager));

  auto device_info = usb_device_manager.CreateAndAddDevice(
      0, 0, "Google", "Gizmo", "1234567890");
  store->GrantDevicePermission(origin, *device_info);

  PermissionInfoList empty_list;
  api_->SetPermissionInfo(empty_list);
  ASSERT_EQ(1u, api_->GetPermissionsCount());

  // Delete the only USB device via its row delete button, which triggers
  // SetPermissionInfo({}, {}) and removes all children of permissions_view_.
  views::Button* button = GetChosenObjectButton(api_->GetChosenObjectChildren());
  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);
  views::test::ButtonTestApi(button).NotifyClick(event);
  EXPECT_EQ(0u, api_->GetPermissionsCount());

  // Now update permissions on the same PageInfoMainView instance.
  // UpdateResetButton and the reset permissions button must not access freed
  // ChosenObjectView pointers from chosen_object_rows_.
  PermissionInfoList list(1);
  list.back().type = ContentSettingsType::IMAGES;
  list.back().setting = CONTENT_SETTING_BLOCK;
  list.back().default_setting = CONTENT_SETTING_ALLOW;
  list.back().source = content_settings::SettingSource::kUser;
  api_->main_view()->SetPermissionInfo(list, ChosenObjectInfoList());
  EXPECT_EQ(1u, api_->GetPermissionsCount());
  ASSERT_NE(nullptr, api_->reset_permissions_button());
  views::test::ButtonTestApi(api_->reset_permissions_button())
      .NotifyClick(event);
}

TEST_F(PageInfoBubbleViewTest,
       SecurityContentViewSetIdentityInfoMultipleTimes) {
  base::test::ScopedFeatureList feature_list(net::features::kVerifyQWACs);
  api_->navigation_handler()->OpenSecurityPage();
  ASSERT_GE(api_->current_view()->children().size(), 2u);
  auto* security_content_view = static_cast<PageInfoSecurityContentView*>(
      api_->current_view()->children()[1]);
  ASSERT_NE(nullptr, security_content_view);

  scoped_refptr<net::X509Certificate> cert =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  ASSERT_TRUE(cert);

  // First call: 1-QWAC + 2-QWAC + certificate.
  PageInfoUI::IdentityInfo identity;
  identity.identity_status = PageInfo::SITE_IDENTITY_STATUS_1QWAC_CERT;
  identity.connection_status = PageInfo::SITE_CONNECTION_STATUS_ENCRYPTED;
  identity.certificate = cert;
  identity.two_qwac = cert;
  security_content_view->SetIdentityInfo(identity);
  EXPECT_NE(nullptr, api_->certificate_button());

  // Second call: regular cert (no 1-QWAC, no 2-QWAC). Must cleanly remove old
  // 1-QWAC, 2-QWAC, and certificate views without dangling raw_ptrs.
  identity.identity_status = PageInfo::SITE_IDENTITY_STATUS_CERT;
  identity.two_qwac = nullptr;
  security_content_view->SetIdentityInfo(identity);
  EXPECT_NE(nullptr, api_->certificate_button());

  // Third call: no certificate at all.
  identity.identity_status = PageInfo::SITE_IDENTITY_STATUS_NO_CERT;
  identity.connection_status = PageInfo::SITE_CONNECTION_STATUS_UNENCRYPTED;
  identity.certificate = nullptr;
  security_content_view->SetIdentityInfo(identity);
  EXPECT_EQ(nullptr, api_->certificate_button());
}

// Regression test for crbug.com/574922161: multiple STORAGE_ACCESS rows must
// be keyed by requesting origin so in-place refreshes update each row
// independently and toggles/resets act on the row's own requesting origin.
TEST_F(PageInfoBubbleViewTest, StorageAccessRowsUpdateAndToggleByOrigin) {
  const GURL top_level_url(kSecureUrl);
  const GURL embedded_a("https://a-embedded.test/");
  const GURL embedded_b("https://b-embedded.test/");
  const GURL embedded_c("https://c-embedded.test/");

  HostContentSettingsMap* content_settings =
      HostContentSettingsMapFactory::GetForProfile(
          web_contents_helper_->profile());
  content_settings->SetContentSettingDefaultScope(
      embedded_a, top_level_url, ContentSettingsType::STORAGE_ACCESS,
      CONTENT_SETTING_ALLOW);
  content_settings->SetContentSettingDefaultScope(
      embedded_b, top_level_url, ContentSettingsType::STORAGE_ACCESS,
      CONTENT_SETTING_BLOCK);

  api_->CreateView(base::RepeatingClosure(), top_level_url);

  ASSERT_EQ(2u, api_->GetPermissionsCount());
  EXPECT_THAT(base::UTF16ToUTF8(api_->GetTextOnView(api_->GetToggleViewAt(0))),
              testing::HasSubstr("a-embedded.test"));
  EXPECT_TRUE(api_->GetPermissionToggleIsOnAt(0));
  EXPECT_THAT(base::UTF16ToUTF8(api_->GetTextOnView(api_->GetToggleViewAt(1))),
              testing::HasSubstr("b-embedded.test"));
  EXPECT_FALSE(api_->GetPermissionToggleIsOnAt(1));

  // Trigger an in-place permission refresh via PageSpecificContentSettings
  // (e.g. a blocked popup while Page Info is open). Row 0 must retain
  // a-embedded.test's state instead of adopting b-embedded.test's state.
  auto* pscs = content_settings::PageSpecificContentSettings::GetForFrame(
      web_contents_helper_->web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(pscs);
  pscs->OnContentBlocked(ContentSettingsType::POPUPS);

  EXPECT_TRUE(api_->GetPermissionToggleIsOnAt(0));
  EXPECT_FALSE(api_->GetPermissionToggleIsOnAt(1));

  // Verify in-place updates reach row 1 independently and a newly appearing
  // requester does not overwrite existing rows.
  content_settings->SetContentSettingDefaultScope(
      embedded_b, top_level_url, ContentSettingsType::STORAGE_ACCESS,
      CONTENT_SETTING_ALLOW);
  content_settings->SetContentSettingDefaultScope(
      embedded_c, top_level_url, ContentSettingsType::STORAGE_ACCESS,
      CONTENT_SETTING_BLOCK);
  api_->presenter()->UpdatePermissions();

  EXPECT_TRUE(api_->GetPermissionToggleIsOnAt(0));
  EXPECT_TRUE(api_->GetPermissionToggleIsOnAt(1));

  content_settings->SetContentSettingDefaultScope(
      embedded_b, top_level_url, ContentSettingsType::STORAGE_ACCESS,
      CONTENT_SETTING_BLOCK);
  content_settings->SetContentSettingDefaultScope(
      embedded_c, top_level_url, ContentSettingsType::STORAGE_ACCESS,
      CONTENT_SETTING_DEFAULT);
  api_->presenter()->UpdatePermissions();

  EXPECT_TRUE(api_->GetPermissionToggleIsOnAt(0));
  EXPECT_FALSE(api_->GetPermissionToggleIsOnAt(1));

  // Clicking row 0's toggle must modify only a-embedded.test.
  const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(), 0, 0);
  views::test::ButtonTestApi(api_->GetToggleViewAt(0)).NotifyClick(event);

  EXPECT_FALSE(api_->GetPermissionToggleIsOnAt(0));
  EXPECT_FALSE(api_->GetPermissionToggleIsOnAt(1));
  EXPECT_EQ(CONTENT_SETTING_BLOCK, content_settings->GetContentSetting(
                                       embedded_a, top_level_url,
                                       ContentSettingsType::STORAGE_ACCESS));
  EXPECT_EQ(CONTENT_SETTING_BLOCK, content_settings->GetContentSetting(
                                       embedded_b, top_level_url,
                                       ContentSettingsType::STORAGE_ACCESS));

  // Clicking row 1's toggle must modify only b-embedded.test.
  views::test::ButtonTestApi(api_->GetToggleViewAt(1)).NotifyClick(event);

  EXPECT_FALSE(api_->GetPermissionToggleIsOnAt(0));
  EXPECT_TRUE(api_->GetPermissionToggleIsOnAt(1));
  EXPECT_EQ(CONTENT_SETTING_BLOCK, content_settings->GetContentSetting(
                                       embedded_a, top_level_url,
                                       ContentSettingsType::STORAGE_ACCESS));
  EXPECT_EQ(CONTENT_SETTING_ALLOW, content_settings->GetContentSetting(
                                       embedded_b, top_level_url,
                                       ContentSettingsType::STORAGE_ACCESS));

  // Resetting permissions must clear both a-embedded.test and b-embedded.test.
  ASSERT_NE(nullptr, api_->reset_permissions_button());
  views::test::ButtonTestApi(api_->reset_permissions_button())
      .NotifyClick(event);

  EXPECT_EQ(CONTENT_SETTING_ASK, content_settings->GetContentSetting(
                                     embedded_a, top_level_url,
                                     ContentSettingsType::STORAGE_ACCESS));
  EXPECT_EQ(CONTENT_SETTING_ASK, content_settings->GetContentSetting(
                                     embedded_b, top_level_url,
                                     ContentSettingsType::STORAGE_ACCESS));
  EXPECT_EQ(0u, api_->GetPermissionsCount());
}

TEST_F(PageInfoBubbleViewTest, StorageAccessLongOriginWrapsWithoutTruncation) {
  constexpr std::u16string_view kRequestingDomain =
      u"accountsgooglecomsecuresigninverificationgatewayportalmailhelps.com";
  constexpr std::u16string_view kTld = u".com";
  const GURL requesting_url("https://" + base::UTF16ToUTF8(kRequestingDomain));
  const GURL embedding_url(kSecureUrl);

  HostContentSettingsMapFactory::GetForProfile(web_contents_helper_->profile())
      ->SetContentSettingDefaultScope(requesting_url, embedding_url,
                                      ContentSettingsType::STORAGE_ACCESS,
                                      CONTENT_SETTING_ALLOW);
  api_->CreateView(base::RepeatingClosure(), embedding_url);
  views::test::RunScheduledLayout(api_->bubble_delegate()->GetWidget());

  ASSERT_EQ(api_->GetPermissionsCount(), 1u);
  PermissionToggleRowView* row = api_->GetPermissionToggleRowAt(0);
  ASSERT_NE(row, nullptr);

  views::Label* origin_label = FindLabelWithText(row, kRequestingDomain);
  ASSERT_NE(origin_label, nullptr);
  EXPECT_TRUE(origin_label->GetAllowCharacterBreak());
  EXPECT_EQ(origin_label->GetDirectionalityMode(),
            gfx::DirectionalityMode::DIRECTIONALITY_AS_URL);
  ASSERT_GT(origin_label->width(), 0);
  // Evaluate single-line preferred width before GetHeightForWidth(), because
  // GetPreferredSize({}) resets full_text_'s display rect.
  EXPECT_LT(origin_label->width(), origin_label->GetPreferredSize({}).width());

  origin_label->GetHeightForWidth(origin_label->width());
  EXPECT_GT(origin_label->GetRequiredLines(), 1u);
  const gfx::Range tld_range(kRequestingDomain.size() - kTld.size(),
                             kRequestingDomain.size());
  EXPECT_FALSE(origin_label->GetSubstringBounds(tld_range).empty());
  EXPECT_FALSE(origin_label->IsDisplayTextTruncated());
}
