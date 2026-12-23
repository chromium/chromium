// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_DESKTOP_CAPTURE_DESKTOP_MEDIA_PICKER_VIEWS_H_
#define CHROME_BROWSER_UI_VIEWS_DESKTOP_CAPTURE_DESKTOP_MEDIA_PICKER_VIEWS_H_

#include <optional>
#include <string>

#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "chrome/browser/media/webrtc/desktop_media_picker.h"
#include "chrome/browser/ui/views/desktop_capture/audio_capture_permission_checker.h"
#include "chrome/browser/ui/views/desktop_capture/desktop_media_list_controller.h"
#include "chrome/browser/ui/views/desktop_capture/desktop_media_pane_view.h"
#include "chrome/browser/ui/views/desktop_capture/screen_capture_permission_checker.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/views/controls/button/toggle_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/tabbed_pane/tabbed_pane_listener.h"
#include "ui/views/window/dialog_delegate.h"

namespace views {
class TabbedPane;
class MdTextButton;
}  // namespace views

class DesktopMediaPickerImpl;

BASE_DECLARE_FEATURE(kDesktopMediaPickerTopLevelWidget);

const DesktopMediaSourceViewStyle& GetGenericScreenStyle();
const DesktopMediaSourceViewStyle& GetSingleScreenStyle();

// Dialog view used for DesktopMediaPickerImpl.
class DesktopMediaPickerDialogView : public views::DialogDelegateView,
                                     public views::TabbedPaneListener {
  METADATA_HEADER(DesktopMediaPickerDialogView, views::DialogDelegateView)

 public:
  DesktopMediaPickerDialogView(
      const DesktopMediaPicker::Params& params,
      DesktopMediaPickerImpl* parent,
      std::vector<std::unique_ptr<DesktopMediaList>> source_lists);
  DesktopMediaPickerDialogView(const DesktopMediaPickerDialogView&) = delete;
  DesktopMediaPickerDialogView& operator=(const DesktopMediaPickerDialogView&) =
      delete;
  ~DesktopMediaPickerDialogView() override;

  void RecordUmaDismissal() const;

  // Called by parent (DesktopMediaPickerImpl) when it's destroyed.
  void DetachParent();

  // Called by DesktopMediaListController.
  void OnSelectionChanged();
  void AcceptSource();
  void AcceptSpecificSource(const content::DesktopMediaID& source);
  void Reject();
  void OnSourceListLayoutChanged();
  void OnDelegatedSourceListDismissed();
  void OnCanReselectChanged(const DesktopMediaListController* controller);

  // views::TabbedPaneListener:
  void TabSelectedAt(int index) override;

  // views::DialogDelegateView:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& /*available_size*/) const override;
  gfx::Size GetMinimumSize() const override;
  bool IsDialogButtonEnabled(ui::mojom::DialogButton button) const override;
  views::View* GetInitiallyFocusedView() override;
  bool Accept() override;
  bool Cancel() override;
  bool ShouldShowCloseButton() const override;
  void OnWidgetInitialized() override;

 private:
  friend class DesktopMediaPickerViewsTestApi;
  friend class DesktopMediaPickerAudioPermissionTest;

  struct DisplaySurfaceCategory {
    DisplaySurfaceCategory(
        DesktopMediaList::Type type,
        std::unique_ptr<DesktopMediaListController> controller,
        bool audio_offered,
        bool audio_checked,
        bool supports_reselect_button);

    DisplaySurfaceCategory(DisplaySurfaceCategory&& other);

    ~DisplaySurfaceCategory();

    DesktopMediaList::Type type;
    std::unique_ptr<DesktopMediaListController> controller;
    // TODO(crbug.com/397167331): Fix `audio_offered`, which is misleading.
    bool audio_offered;  // Whether the audio-checkbox should be visible.
    bool audio_checked;  // Whether the audio-checkbox is checked.
    // Whether to show a button to allow re-selecting a choice within this
    // category. Primarily used if there is a separate selection surface that we
    // may need to re-open.
    bool supports_reselect_button;
    raw_ptr<DesktopMediaPaneView> pane = nullptr;
  };

  // Whether audio-capture is supported for display surfaces of type `type`.
  bool AudioSupported(DesktopMediaList::Type type) const;

  // Whether audio-capture is requested for display surfaces of type `type`.
  //
  // While getDisplayMedia({audio: true}) would normally ask for audio for
  // all display surfaces of types where audio-capture is supported,
  // there are options that Web apps can use in order to specify that the
  // user should only be prompted for audio if a specific type is used.
  // (For example, excluding system-audio or window-audio.)
  bool AudioRequestedForType(DesktopMediaList::Type type) const;

  void ConfigureUIForNewPane(int index);
  void StoreAudioCheckboxState();
  void RemoveCurrentPaneUI();
  void MaybeCreateReselectButtonForPane(const DisplaySurfaceCategory& category);

  std::u16string GetLabelForAudioToggle(
      const DisplaySurfaceCategory& category) const;

  // Sets up the view for the pane based on the passed-in content_view and the
  // corresponding category object.
  std::unique_ptr<views::View> SetupPane(
      DesktopMediaList::Type type,
      std::unique_ptr<DesktopMediaListController> controller,
      bool audio_offered,
      bool audio_checked,
      bool supports_reselect_button,
      std::unique_ptr<views::View> content_view);

  void OnSourceTypeSwitched(int index);

  int GetSelectedTabIndex() const;

  const DesktopMediaListController* GetSelectedController() const;
  DesktopMediaListController* GetSelectedController();

  DesktopMediaList::Type GetSelectedSourceListType() const;
  bool IsAudioSharingApprovedByUser() const;

  // Records the number of tabs, windows and screens that were available
  // for the user to choose from when they eventually made their selection
  // of which tab/window/screen to capture.
  //
  // Note: The number of sources available can flactuate over time while
  // the media-picker is open. We only record the number at the end,
  // when the user either chooses what to capture, or chooses
  // not to capture anything.
  void RecordSourceCountsUma();

  // Records the state of the audio toggle at the time when the user approved
  // the capture. If the audio toggle is not present, the histogram
  // distinguishes the reason for its absence.
  void RecordAudioToggleUma(const content::DesktopMediaID& source);

  // Counts the number of sources of a given type.
  // * Returns nullopt if such sources are not offered to the user due to
  //   a configuration of the picker.
  // * Returns 0 if such sources were supposed to be offered to the user,
  //   but no such sources were available.
  std::optional<int> CountSourcesOfType(DesktopMediaList::Type type);

  // Returns the message ID for the system audio toggle label. Used by the
  // screen pane, and by the window pane when it offers system audio.
  int GetLabelForShareSystemAudioToggle() const;
  // Returns the message ID for the window pane's audio label, based on
  // `window_audio_type_offered_`: a hint if no audio is offered, the
  // application audio label, or GetLabelForShareSystemAudioToggle().
  int GetLabelForWindowPaneAudioToggle() const;

  // Returns true if `window_audio_type_offered_` is not
  // `content::DesktopMediaID::AudioType::AUDIO_TYPE_NONE`.
  bool IsWindowAudioOffered() const;

  // Called when the user toggles the audio sharing checkbox in the active pane.
  // Updates the OK button label and the audio recommendation visibility.
  void OnAudioShareToggled();

  // Updates the OK (Share) button label based on whether audio sharing is
  // currently approved by the user (e.g. "Share" vs "Share with Audio").
  // Only applies to getDisplayMedia requests.
  void UpdateOkButtonLabel();

#if BUILDFLAG(IS_MAC)
  void OnPermissionUpdate(bool has_permission);
  void OnAudioSharingApprovedByUserUpdate();
  void OnAudioPermissionUpdate();
  // Checks and updates the system audio permission warning banner state for the
  // pane at the given `index`. Shows the warning if the user has approved
  // sharing audio but system-level audio capture permission is denied.
  // Otherwise, hides it.
  void UpdateAudioPermissionsWarningState(int index);
  void RecordUserActionOnDeniedAudioPermissionUma(
      std::optional<content::DesktopMediaID> source) const;
#endif

  // The picker is a top-level window that can outlive the requesting
  // WebContents until it closes, so hold it weakly.
  const base::WeakPtr<content::WebContents> web_contents_;
  const DesktopMediaPicker::Params::RequestSource request_source_;
  // True if getDisplayMedia() was called with `audioSelection: "preferred"`.
  // If so, the system audio toggle defaults to on, and the picker recommends
  // sharing audio while the toggle is off.
  const bool audio_selection_preferred_;
  const bool audio_requested_;
  const bool force_audio_on_;
  // JS-exposed as systemAudio.
  const bool screen_exclude_system_audio_requested_;
  // Indicates whether audio is currently being offered for screen captures.
  const bool is_screen_audio_offered_;
  // JS-exposed as windowAudio.
  const blink::mojom::WindowAudioPreference window_audio_type_requested_;
  // Indicates whether audio is currently being offered for window captures.
  const content::DesktopMediaID::AudioType window_audio_type_offered_;
  // If set to true, audio is captured, but is no longer played out over the
  // user's local speakers. Effective only if audio shared.
  const bool suppress_local_audio_playback_;
  // If set to true, audio produced by Chromium should be excluded from the
  // captured audio track. Effective only if audio shared.
  const bool restrict_own_audio_;
  const content::GlobalRenderFrameHostId capturer_global_id_;

  raw_ptr<DesktopMediaPickerImpl> parent_;

  raw_ptr<views::Label> description_label_ = nullptr;

  raw_ptr<views::MdTextButton> reselect_button_ = nullptr;

  raw_ptr<views::TabbedPane> tabbed_pane_ = nullptr;
  std::vector<DisplaySurfaceCategory> categories_;
  int previously_selected_category_ = 0;

  std::optional<content::DesktopMediaID> accepted_source_;

#if BUILDFLAG(IS_WIN)
  // Track the session ID for excluding Picture-in-Picture windows from screen
  // capture while this picker is open (Windows only).
  std::optional<base::UnguessableToken> pip_exclusion_session_id_;

  // Set to true when the user accepts/confirms the dialog, indicating that
  // the actual screen capture session is about to start.
  bool accepted_ = false;
#endif

#if BUILDFLAG(IS_MAC)
  std::unique_ptr<ScreenCapturePermissionChecker>
      screen_capture_permission_checker_;
  std::unique_ptr<AudioCapturePermissionChecker>
      audio_capture_permission_checker_;
#endif

  // For recording dialog-duration UMA histograms.
  const base::TimeTicks dialog_open_time_;

  base::OnceClosure on_picker_destroying_;

  base::WeakPtrFactory<DesktopMediaPickerDialogView> weak_factory_{this};
};

// Implementation of DesktopMediaPicker for Views.
class DesktopMediaPickerImpl : public DesktopMediaPicker {
 public:
  DesktopMediaPickerImpl();
  DesktopMediaPickerImpl(const DesktopMediaPickerImpl&) = delete;
  DesktopMediaPickerImpl& operator=(const DesktopMediaPickerImpl&) = delete;
  ~DesktopMediaPickerImpl() override;

  void NotifyDialogResult(
      base::expected<content::DesktopMediaID,
                     blink::mojom::MediaStreamRequestResult> result);

  // DesktopMediaPicker:
  void Show(const DesktopMediaPicker::Params& params,
            std::vector<std::unique_ptr<DesktopMediaList>> source_lists,
            DoneCallback done_callback) override;

  DesktopMediaPickerDialogView* GetDialogViewForTesting() const {
    return dialog_;
  }

 private:
  friend class DesktopMediaPickerViewsTestApi;

  DoneCallback callback_;

  Params::RequestSource request_source_;

  // The |dialog_| is owned by the corresponding views::Widget instance.
  // When DesktopMediaPickerImpl is destroyed the |dialog_| is destroyed
  // asynchronously by closing the widget.
  raw_ptr<DesktopMediaPickerDialogView> dialog_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_DESKTOP_CAPTURE_DESKTOP_MEDIA_PICKER_VIEWS_H_
