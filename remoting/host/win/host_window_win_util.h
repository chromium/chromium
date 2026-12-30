// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_WIN_HOST_WINDOW_WIN_UTIL_H_
#define REMOTING_HOST_WIN_HOST_WINDOW_WIN_UTIL_H_

#include <windows.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/auto_reset.h"
#include "base/time/time.h"
#include "base/win/scoped_gdi_object.h"

namespace remoting {

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

// Identifier registered with `RegisterHotKey()` for the Ctrl+Alt+Esc shortcut.
inline constexpr int kDisconnectHotkeyId = 1000;

// Window class name used for per-monitor privacy overlay backdrop windows.
inline constexpr wchar_t kPrivacyOverlayClassName[] =
    L"ChromotingPrivacyOverlay";

// Fallback font face name if `SPI_GETNONCLIENTMETRICS` fails.
inline constexpr wchar_t kFallbackFontName[] = L"Segoe UI";

// Branded Google Blue background color and white foreground color used when
// Windows High Contrast mode is not active.
inline constexpr COLORREF kGoogleBlueColor = RGB(26, 115, 232);
inline constexpr COLORREF kWhiteColor = RGB(255, 255, 255);

// Corner radius (in 96-DPI base pixels) for the Disconnect window and button
// dialog.
inline constexpr int kBaseWindowBorderRadius = 14;

// Border stroke width (in 96-DPI base pixels) around the Disconnect button
// dialog so it stands out against the backdrop.
inline constexpr int kBaseButtonBorderWidth = 2;

// Margin between dialog controls (in dialog units) and fallback pixel values
// at 96 DPI when dialog font metrics cannot be queried.
inline constexpr int kWindowTextMargin = 8;
inline constexpr int kDefaultControlMarginPx = 12;
inline constexpr int kDefaultButtonTextWidthPx = 100;
inline constexpr int kDefaultButtonHeightPx = 24;
inline constexpr int kBaseButtonFontSize = 14;

// Layout constants (in 96-DPI base pixels) for the privacy overlay backdrop
// and floating Disconnect button dialog.
inline constexpr int kBaseIconSize = 64;
inline constexpr int kBaseTitleFontSize = 28;
inline constexpr int kBaseBodyFontSize = 18;
inline constexpr int kBaseHintFontSize = 14;
inline constexpr int kBaseVerticalSpacing = 16;
inline constexpr int kBaseButtonTopOffset = 72;

// Preferred horizontal screen-edge margin (in 96-DPI base pixels) on each side
// of the Disconnect button dialog before wrapping onto multiple lines.
inline constexpr int kBaseButtonOuterMargin = 16;

// Maximum width ratio (numerator / denominator) of the monitor width allocated
// to centered text blocks on the backdrop before word-wrapping.
inline constexpr int kMaxTextWidthNumerator = 4;
inline constexpr int kMaxTextWidthDenominator = 5;

// Minimum movement threshold (in physical screen pixels) required before local
// pointer activity reveals the Disconnect window or button, filtering out 1px
// hardware or software cursor jitter.
inline constexpr int kMouseJitterThresholdPx = 1;

// The amount of time to wait before hiding the Disconnect window or button
// after local input stops.
inline constexpr base::TimeDelta kAutoHideTimeout = base::Seconds(10);

// Supported range for the user's OS Accessibility text scale factor
// ("Settings -> Accessibility -> Text size", 100%–225%) and the baseline 96-DPI
// typeface and pixel height of the default Windows 9pt message font
// (`lfMessageFont`).
inline constexpr double kMinTextScaleFactor = 1.0;
inline constexpr double kMaxTextScaleFactor = 2.25;
inline constexpr wchar_t kDefaultSystemMessageFontFaceName[] = L"Segoe UI";
inline constexpr int kDefaultSystemMessageFontHeightPx = 12;

// Scales a 96-DPI base pixel measurement to the specified `dpi`.
int ScaleForDpi(int value, UINT dpi);

// Returns the text scale implied by a 96-DPI `SPI_GETNONCLIENTMETRICS`
// `lfMessageFont` relative to `kDefaultSystemMessageFontHeightPx` (12px for 9pt
// `Segoe UI`), or `kMinTextScaleFactor` (1.0) if `message_font` uses a positive
// cell height (`lfHeight >= 0`, which includes internal leading) or a
// non-`Segoe UI` typeface whose default baseline may exceed 12px.
double ComputeNonClientMessageFontScale(const LOGFONTW& message_font);

// Scales a 96-DPI base pixel measurement (such as a font height or
// text-dependent control dimension) by both `dpi` and `text_scale` (clamped to
// `[kMinTextScaleFactor, kMaxTextScaleFactor]`) in a single rounding step.
int ScaleForDpiAndTextScale(int value, UINT dpi, double text_scale);

// Overrides the `text_scale` returned by `GetSessionUserDisplaySettings()` in
// unit tests so font layout tests run hermetically regardless of the host
// machine's accessibility settings.
base::AutoReset<std::optional<double>> ScopedOverrideTextScaleFactorForTesting(
    double text_scale);

// Combined text scale and display language preferences for the active WTS
// session user, queried with a single session-token/SID lookup:
// - `text_scale`: OS text scale multiplier clamped to
//   `[kMinTextScaleFactor, kMaxTextScaleFactor]`, preferring the Windows
//   Accessibility `TextScaleFactor` registry preference (treating the logged-in
//   WTS session user's `HKEY_USERS\<sid>` hive as authoritative when running as
//   `SYSTEM`, and falling back to `HKEY_CURRENT_USER` only when
//   `WTSQueryUserToken()` fails) and falling back to the 96-DPI-normalized
//   `SPI_GETNONCLIENTMETRICS` `Segoe UI` message font character height when
//   `TextScaleFactor` is unset.
// - `preferred_ui_languages`: Windows display language preference
//   (`MUI_LANGUAGE_NAME`s, most preferred first) read from
//   `HKEY_USERS\<sid>\Control Panel\Desktop\PreferredUILanguages`, or empty
//   when no user is logged on, when the process cannot query the session user's
//   token (non-SYSTEM processes, which already run with the user's UI
//   language), or when no display language other than the system default is
//   configured.
struct SessionUserDisplaySettings {
  double text_scale = kMinTextScaleFactor;
  std::vector<std::wstring> preferred_ui_languages;
};

// Queries the active WTS session user's text scale and preferred UI languages
// while sharing a single WTS session user SID lookup.
SessionUserDisplaySettings GetSessionUserDisplaySettings();

// Overrides the `preferred_ui_languages` returned by
// `GetSessionUserDisplaySettings()` in unit tests. `languages` must be non-null
// and outlive the returned `AutoReset`.
base::AutoReset<const std::vector<std::wstring>*>
ScopedOverrideSessionUserPreferredUILanguagesForTesting(
    const std::vector<std::wstring>* languages);

// Sets the calling thread's preferred UI languages to `languages` for its
// lifetime, so `LoadStringW()` and dialog templates resolve localized
// resources in those languages, then restores the thread's previous preferred
// UI languages (clearing them if none were set). Does nothing if `languages` is
// empty.
class ScopedThreadPreferredUILanguages {
 public:
  explicit ScopedThreadPreferredUILanguages(
      const std::vector<std::wstring>& languages);
  ScopedThreadPreferredUILanguages(const ScopedThreadPreferredUILanguages&) =
      delete;
  ScopedThreadPreferredUILanguages& operator=(
      const ScopedThreadPreferredUILanguages&) = delete;
  ~ScopedThreadPreferredUILanguages();

 private:
  bool applied_ = false;
  std::vector<std::wstring> previous_languages_;
};

// Queries the effective per-monitor DPI for `monitor`, falling back to the
// window DPI of `hwnd` or `USER_DEFAULT_SCREEN_DPI` (96) if unavailable.
UINT GetMonitorDpi(HMONITOR monitor, HWND hwnd);

// Returns the DPI at which the dialog manager laid out `dialog`'s template
// (dialog units, template font, and control sizes): the system DPI
// (`GetDpiForSystem()`) for Per-Monitor (V1) dialogs, or `GetDpiForWindow()`
// for system-aware (which returns the system DPI), Per-Monitor V2, and
// DPI-unaware dialogs. Falls back to `USER_DEFAULT_SCREEN_DPI` (96).
// For Per-Monitor (V1) dialogs, the calling thread must share `dialog`'s DPI
// awareness context (not DPI-unaware), because `GetDpiForSystem()` returns 96
// on a DPI-unaware thread.
UINT GetDialogTemplateDpi(HWND dialog);

// Overrides `GetDialogTemplateDpi()` in unit tests so a template DPI that
// differs from the monitor DPI can be simulated.
base::AutoReset<std::optional<UINT>> ScopedOverrideDialogTemplateDpiForTesting(
    UINT dpi);

// Queries whether a Windows High Contrast accessibility theme is currently
// active. When active, system colors (`COLOR_WINDOW` / `COLOR_WINDOWTEXT`) must
// be used instead of hardcoded branding colors.
bool IsHighContrastEnabled();

// Applies `WDA_EXCLUDEFROMCAPTURE` to `hwnd` so the window is excluded from
// screen capture, then reads the display affinity back to confirm it. Call it
// after `hwnd`'s final extended style (including `WS_EX_LAYERED`) and layered
// attributes (`SetLayeredWindowAttributes()`) are set so the retry path can
// save and restore them. In production, returns false whenever capture
// exclusion fails or cannot be confirmed so `PrivacyOverlayWin` fails closed
// rather than displaying an opaque curtain that would be captured and streamed
// to the remote client.
//
// The exclusion is system-wide, not specific to the host's capturer: the
// window is displayed only on a monitor and is omitted from every capture
// path, including local screenshot and recording tools (PrintScreen, Snipping
// Tool, Game Bar). Those local tools therefore capture the desktop beneath the
// overlay. `SetWindowDisplayAffinity()` has no per-capturer form.
bool ApplyCaptureExclusion(HWND hwnd);

// Allows `ApplyCaptureExclusion()` to succeed in unit tests running on headless
// bots where `SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE)` fails with
// `ERROR_INVALID_PARAMETER`, `ERROR_NOT_SUPPORTED`, or `ERROR_ACCESS_DENIED`.
// It does not mask a failure to restore a layered window or a display affinity
// mismatch after a successful call.
base::AutoReset<bool> ScopedAllowCaptureExclusionFailureForTesting();

// Makes `ApplyCaptureExclusion()` skip the initial layered
// `SetWindowDisplayAffinity()` call and take its `ERROR_NOT_ENOUGH_MEMORY`
// retry path (temporarily clearing `WS_EX_LAYERED`) for layered windows in unit
// tests.
base::AutoReset<bool> ScopedForceLayeredCaptureExclusionRetryForTesting();

// Bypasses `SetWindowDisplayAffinity()` (treating it as succeeded) for non-null
// windows inside `ApplyCaptureExclusion()` while `GetWindowDisplayAffinity()`
// reports `affinity`, allowing tests to verify post-success readback handling
// deterministically even on headless bots.
base::AutoReset<std::optional<DWORD>>
ScopedSimulateCaptureExclusionAffinityReadbackForTesting(DWORD affinity);

// Limits `ScopedSimulateCaptureExclusionAffinityReadbackForTesting()` to
// windows whose class is `window_class`, so a test can fail capture exclusion
// for one kind of window. `window_class` must outlive the returned `AutoReset`.
base::AutoReset<std::wstring_view>
ScopedLimitSimulatedAffinityToWindowClassForTesting(
    std::wstring_view window_class);

// Registers the Ctrl+Alt+Esc disconnect shortcut (`kDisconnectHotkeyId`) for
// `hwnd`. Returns false if `hwnd` is null or `RegisterHotKey()` fails.
bool RegisterDisconnectHotKey(HWND hwnd);

// Unregisters the Ctrl+Alt+Esc disconnect shortcut (`kDisconnectHotkeyId`)
// previously registered for `hwnd`.
void UnregisterDisconnectHotKey(HWND hwnd);

// Overrides `RegisterDisconnectHotKey()` and `UnregisterDisconnectHotKey()` in
// unit tests so parallel test-launcher worker processes sharing an interactive
// desktop (`WinSta0\Default`) do not contend on the desktop-global Win32
// `RegisterHotKey()` table. Because `UnregisterDisconnectHotKey()` is a no-op
// while an override is active, the returned `base::AutoReset` must span the
// full `RegisterDisconnectHotKey()` / `UnregisterDisconnectHotKey()` lifetime.
base::AutoReset<std::optional<bool>> ScopedOverrideHotKeyRegistrationForTesting(
    bool succeed);

// Counts non-null `UnregisterDisconnectHotKey()` calls into `*count` while
// active (including when hotkey registration is overridden for testing).
// `count` must be non-null and outlive the returned `AutoReset`.
base::AutoReset<int*> ScopedCountHotKeyUnregistrationsForTesting(int* count);

// Enumerates the virtual-screen bounding rectangles of all active physical
// displays, falling back to `GetSystemMetrics` virtual/primary screen metrics
// if `EnumDisplayMonitors()` returns no monitors (e.g. on headless bots).
std::vector<RECT> GetActiveMonitorRects();

// Overrides the rectangles returned by `GetActiveMonitorRects()` in unit tests.
// An empty `rects` simulates a host with no usable display (the system metrics
// fallback is not used). `rects` must be non-null and outlive the returned
// `AutoReset`.
base::AutoReset<const std::vector<RECT>*>
ScopedOverrideActiveMonitorRectsForTesting(const std::vector<RECT>* rects);

// Retrieves the full localized text of `hwnd` without fixed-buffer truncation.
bool GetWindowTextString(HWND hwnd, std::wstring* text);

// Measures the single-line pixel width of `text` when rendered in `control`'s
// current font.
bool GetControlTextWidth(HWND control,
                         std::wstring_view text,
                         bool is_rtl,
                         LONG* width);

// Measures the multi-line word-wrapped pixel width and height of `text` within
// `max_width` when rendered in `control`'s current font. Note that GDI
// `DT_WORDBREAK` does not break within a single word, so `text_size->cx` may
// exceed `max_width` when `text` contains an unbroken word wider than
// `max_width`.
bool MeasureControlWrappedText(HWND control,
                               std::wstring_view text,
                               bool is_rtl,
                               LONG max_width,
                               SIZE* text_size);

// Loads a localized string resource from the current module's `STRINGTABLE`
// using a zero-copy read-only resource pointer.
std::wstring LoadModuleString(UINT resource_id);

// Creates a GDI font using the localized typeface from the system UI message
// font (`SPI_GETNONCLIENTMETRICS` `lfMessageFont`) while explicitly overriding
// `lfHeight` to `-abs(pixel_height)` and `lfWeight` to `weight` (avoiding
// double-scaling if `lfMessageFont` is already enlarged), so CJK, Indic, and
// RTL scripts use the appropriate localized system font family and
// `DEFAULT_CHARSET` GDI font linking.
base::win::ScopedGDIObject<HFONT> CreateOverlayFont(int pixel_height,
                                                    LONG weight);

// Pairs a GDI `font` handle with its localized `text` for a single centered
// text band on the privacy overlay backdrop.
struct BackdropTextBlock {
  HFONT font = nullptr;
  std::wstring_view text;
};

// Returns the `DrawTextW()` format flags used to both measure and render
// centered backdrop text blocks.
UINT GetBackdropDrawTextFlags(bool is_rtl);

// Computed layout geometry (in physical client/monitor pixels) and `DrawTextW`
// flags for the centered icon, product title, sharing message, and optional
// disconnect hotkey hint rendered on each per-monitor privacy overlay backdrop.
struct BackdropContentLayout {
  UINT draw_text_flags = 0;
  int max_text_width = 0;
  int text_left = 0;
  int text_right = 0;
  int icon_size = 0;
  int icon_left = 0;
  int icon_top = 0;
  int title_top = 0;
  int title_bottom = 0;
  int title_height = 0;
  int center_y = 0;
  int body_top = 0;
  int body_height = 0;
  int hint_gap = 0;
  int hint_top = 0;
  int hint_height = 0;
  int below_center_height = 0;
};

// Computes the centered backdrop content layout for a `client_width` x
// `client_height` surface at `dpi` and `text_scale`. Shared by
// `PrivacyOverlayWin::PaintBackdrop` and
// `PrivacyOverlayWin::PositionDisconnectButton` (as well as unit tests) so
// Disconnect button placement and backdrop text rendering never drift out of
// sync.
BackdropContentLayout ComputeBackdropContentLayout(HDC dc,
                                                   int client_width,
                                                   int client_height,
                                                   UINT dpi,
                                                   double text_scale,
                                                   bool is_rtl,
                                                   BackdropTextBlock title,
                                                   BackdropTextBlock body,
                                                   BackdropTextBlock hint);

}  // namespace remoting

#endif  // REMOTING_HOST_WIN_HOST_WINDOW_WIN_UTIL_H_
