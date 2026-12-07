// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/command_line.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/content_settings/content_setting_image_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/location_bar/content_setting_image_view.h"
#include "chrome/browser/ui/views/location_bar/webui_location_bar.h"
#include "chrome/browser/ui/views/page_info/page_info_main_view.h"
#include "chrome/browser/ui/views/page_info/permission_toggle_row_view.h"
#include "chrome/browser/ui/views/permissions/permission_prompt_bubble_base_view.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/strings/grit/components_strings.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/interaction/interaction_test_util_views.h"
#include "ui/views/views_switches.h"

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kWebContentsElementId);

}  // namespace

// Test permissions UI behavior when the flag BlockMidiByDefault is enabled.
class MidiPermissionsFlowInteractiveUITest : public InteractiveBrowserTest {
 public:
  MidiPermissionsFlowInteractiveUITest() {
    feature_list_.InitAndEnableFeature(blink::features::kBlockMidiByDefault);
    https_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
  }

  ~MidiPermissionsFlowInteractiveUITest() override = default;
  MidiPermissionsFlowInteractiveUITest(
      const MidiPermissionsFlowInteractiveUITest&) = delete;
  void operator=(const MidiPermissionsFlowInteractiveUITest&) = delete;

  void SetUp() override {
    https_server()->SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server()->ServeFilesFromSourceDirectory(GetChromeTestDataDir());

    ASSERT_TRUE(https_server()->InitializeAndListen());
    InteractiveBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    content::SetupCrossSiteRedirector(https_server());
    https_server()->StartAcceptingConnections();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InteractiveBrowserTest::SetUpCommandLine(command_line);
    // Disables the disregarding of potentially unintended input events.
    command_line->AppendSwitch(
        views::switches::kDisableInputEventActivationProtectionForTesting);
  }

  void TearDownOnMainThread() override {
    EXPECT_TRUE(https_server()->ShutdownAndWaitUntilComplete());
    InteractiveBrowserTest::TearDownOnMainThread();
  }

  net::EmbeddedTestServer* https_server() { return https_server_.get(); }

  auto NavigateAndRequestMidi() {
    return Steps(
        InstrumentTab(kWebContentsElementId),
        NavigateWebContents(kWebContentsElementId, GetURL()),
        // TODO(crbug.com/40063295) Change this call back to just
        // `navigator.requestMIDIAccess` once the feature is ready
        ExecuteJs(kWebContentsElementId,
                  "() => { navigator.requestMIDIAccess( { sysex: true } ) }"),
        WaitForShow(PermissionPromptBubbleBaseView::kMainViewId));
  }

  auto VerifyMidiIndicator(const gfx::VectorIcon* expected_rounded_icon,
                           const gfx::VectorIcon* expected_old_icon,
                           int expected_tooltip_string_id) {
    return AfterShow(
        ContentSettingImageModel::kMidiSysexIconElementId,
        [this, expected_rounded_icon, expected_old_icon,
         expected_tooltip_string_id](ui::TrackedElement* element) {
          const gfx::VectorIcon* icon = nullptr;
          const gfx::VectorIcon* icon_badge = nullptr;
          std::u16string tooltip_text;
          if (features::IsWebUILocationBarEnabled()) {
            auto* location_bar = static_cast<WebUILocationBar*>(
                BrowserWindow::FromBrowser(browser())->GetLocationBar());
            auto* model =
                location_bar->content_setting_image_control().GetModel(
                    ContentSettingImageModel::ImageType::kMidiSysex);
            ASSERT_TRUE(model);
            icon = model->icon();
            icon_badge = model->get_icon_badge();
            tooltip_text = model->get_tooltip();
          } else {
            auto* element_view = AsView<ContentSettingImageView>(element);
            ASSERT_TRUE(element_view);
            icon = element_view->get_icon_for_testing();
            icon_badge = element_view->get_icon_badge_for_testing();
            tooltip_text = element_view->get_tooltip_text_for_testing();
          }
          EXPECT_EQ(icon, features::IsRoundedIconsEnabled()
                              ? expected_rounded_icon
                              : expected_old_icon);
          EXPECT_EQ(icon_badge, &gfx::VectorIcon::EmptyIcon());
          EXPECT_EQ(tooltip_text,
                    l10n_util::GetStringUTF16(expected_tooltip_string_id));
        });
  }

 protected:
  GURL GetURL() {
    return https_server()->GetURL("a.test", "/permissions/requests.html");
  }

  std::unique_ptr<net::EmbeddedTestServer> https_server_;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Display MIDI permission prompt.
IN_PROC_BROWSER_TEST_F(MidiPermissionsFlowInteractiveUITest, PermissionPrompt) {
  RunTestSequence(
      NavigateAndRequestMidi(),
      CheckViewProperty(
          PermissionPromptBubbleBaseView::kMainViewId,
          &PermissionPromptBubbleBaseView::GetPermissionFragmentForTesting,
          l10n_util::GetStringFUTF16(
              IDS_PERMISSIONS_BUBBLE_PROMPT_ACCESSIBLE_TITLE_ONE_PERM, u"",
              l10n_util::GetStringUTF16(IDS_MIDI_SYSEX_PERMISSION_FRAGMENT))));
}

// Display MIDI permission state in page info when denied.
IN_PROC_BROWSER_TEST_F(MidiPermissionsFlowInteractiveUITest,
                       BlockedMidiPermissionInPageInfo) {
  RunTestSequence(
      NavigateAndRequestMidi(),
      PressButton(PermissionPromptBubbleBaseView::kBlockButtonElementId),
      WaitForHide(PermissionPromptBubbleBaseView::kMainViewId),
      PressButton(kLocationIconElementId),  // open page info.
      AfterShow(
          PageInfoMainView::kMainLayoutElementId,
          [this](ui::TrackedElement* element) {
            bool includes_midi_sysex = false;
            for (PermissionToggleRowView* permission_toggle_row :
                 AsView<PageInfoMainView>(element)->GetToggleRowsForTesting()) {
              if (permission_toggle_row->GetRowTitleForTesting() ==
                  l10n_util::GetStringUTF16(
                      IDS_SITE_SETTINGS_TYPE_MIDI_SYSEX)) {
                includes_midi_sysex = true;
              }
            }
            EXPECT_TRUE(includes_midi_sysex);
          }));
}

// Display MIDI permission state in page info when allowed.
IN_PROC_BROWSER_TEST_F(MidiPermissionsFlowInteractiveUITest,
                       AllowedMidiPermissionInPageInfo) {
  RunTestSequence(
      NavigateAndRequestMidi(),
      PressButton(PermissionPromptBubbleBaseView::kAllowButtonElementId),
      WaitForHide(PermissionPromptBubbleBaseView::kMainViewId),
      PressButton(kLocationIconElementId),  // open page info.
      AfterShow(
          PageInfoMainView::kMainLayoutElementId,
          [this](ui::TrackedElement* element) {
            bool includes_midi_sysex = false;
            for (PermissionToggleRowView* permission_toggle_row :
                 AsView<PageInfoMainView>(element)->GetToggleRowsForTesting()) {
              if (permission_toggle_row->GetRowTitleForTesting() ==
                  l10n_util::GetStringUTF16(
                      IDS_SITE_SETTINGS_TYPE_MIDI_SYSEX)) {
                includes_midi_sysex = true;
              }
            }
            EXPECT_TRUE(includes_midi_sysex);
          }));
}

// Display blockage indicator of MIDI when blocked.
IN_PROC_BROWSER_TEST_F(MidiPermissionsFlowInteractiveUITest,
                       BlockedMidiPermissionIndicator) {
  RunTestSequence(
      NavigateAndRequestMidi(),
      PressButton(PermissionPromptBubbleBaseView::kBlockButtonElementId),
      WaitForHide(PermissionPromptBubbleBaseView::kMainViewId),
      VerifyMidiIndicator(&vector_icons::kPianoOffIcon,
                          &vector_icons::kMidiOffChromeRefreshOldIcon,
                          IDS_BLOCKED_MIDI_SYSEX_MESSAGE));
}

// Display in-use indicator of MIDI when allowed.
IN_PROC_BROWSER_TEST_F(MidiPermissionsFlowInteractiveUITest,
                       AllowedMidiPermissionIndicator) {
  RunTestSequence(
      NavigateAndRequestMidi(),
      PressButton(PermissionPromptBubbleBaseView::kAllowButtonElementId),
      WaitForHide(PermissionPromptBubbleBaseView::kMainViewId),
      VerifyMidiIndicator(&vector_icons::kPianoIcon,
                          &vector_icons::kMidiChromeRefreshOldIcon,
                          IDS_ALLOWED_MIDI_SYSEX_MESSAGE));
}
