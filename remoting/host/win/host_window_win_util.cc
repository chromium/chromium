// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/win/host_window_win_util.h"

#include <shellscalingapi.h>
#include <wtsapi32.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/containers/span.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_util.h"
#include "base/win/access_token.h"
#include "base/win/current_module.h"
#include "base/win/registry.h"
#include "base/win/scoped_gdi_object.h"
#include "base/win/scoped_handle.h"
#include "base/win/scoped_hdc.h"
#include "base/win/scoped_select_object.h"
#include "base/win/sid.h"

namespace remoting {

namespace {

constexpr wchar_t kAccessibilityRegistryPath[] =
    L"Software\\Microsoft\\Accessibility";
constexpr wchar_t kTextScaleFactorValueName[] = L"TextScaleFactor";
constexpr wchar_t kDesktopRegistryPath[] = L"Control Panel\\Desktop";
constexpr wchar_t kPreferredUILanguagesValueName[] = L"PreferredUILanguages";

bool g_allow_capture_exclusion_failure_for_testing = false;
bool g_force_layered_capture_exclusion_retry_for_testing = false;
std::optional<DWORD> g_simulated_affinity_readback_for_testing;
std::wstring_view g_simulated_affinity_window_class_for_testing;
std::optional<bool> g_hotkey_registration_override_for_testing;
int* g_hotkey_unregister_count_for_testing = nullptr;
std::optional<double> g_text_scale_override_for_testing;
std::optional<UINT> g_dialog_template_dpi_override_for_testing;
const std::vector<std::wstring>* g_ui_languages_override_for_testing = nullptr;
const std::vector<RECT>* g_monitor_rects_override_for_testing = nullptr;

// Returns the SDDL SID of the user logged on to this process's WTS session if
// `WTSQueryUserToken()` succeeds. In Me2Me sessions, `remoting_desktop.exe`
// runs as `NT AUTHORITY\SYSTEM` inside the interactive user's session, so
// `HKEY_CURRENT_USER` and the process's UI language belong to SYSTEM rather
// than the logged-in user. Returns `std::nullopt` for non-SYSTEM processes
// (`ERROR_PRIVILEGE_NOT_HELD` in It2Me hosts and unit tests) and before logon
// (`ERROR_NO_TOKEN`).
std::optional<std::wstring> GetSessionUserSid() {
  DWORD session_id = 0;
  HANDLE raw_user_token = nullptr;
  if (!ProcessIdToSessionId(GetCurrentProcessId(), &session_id) ||
      !WTSQueryUserToken(session_id, &raw_user_token)) {
    return std::nullopt;
  }
  base::win::ScopedHandle user_token(raw_user_token);
  std::optional<base::win::AccessToken> access_token =
      base::win::AccessToken::FromToken(std::move(user_token));
  if (!access_token) {
    return std::nullopt;
  }
  return access_token->User().ToSddlString();
}

// Splits a `MUI_LANGUAGE_NAME` multi-string (`PZZWSTR`) of `size` characters
// into its non-empty language names.
std::vector<std::wstring> SplitMultiString(const wchar_t* buffer, size_t size) {
  std::vector<std::wstring> result;
  std::wstring_view remaining(buffer, size);
  while (!remaining.empty()) {
    size_t end = remaining.find(L'\0');
    std::wstring_view item = remaining.substr(0, end);
    if (!item.empty()) {
      result.emplace_back(item);
    }
    if (end == std::wstring_view::npos) {
      break;
    }
    remaining.remove_prefix(end + 1);
  }
  return result;
}

// Returns the calling thread's own preferred UI languages (not merged with the
// process, user, or system fallbacks).
std::vector<std::wstring> GetThreadOwnPreferredUILanguages() {
  constexpr DWORD kFlags = MUI_LANGUAGE_NAME | MUI_THREAD_LANGUAGES;
  ULONG num_languages = 0;
  ULONG buffer_size = 0;
  if (!GetThreadPreferredUILanguages(kFlags, &num_languages, nullptr,
                                     &buffer_size) ||
      buffer_size == 0) {
    return {};
  }
  std::vector<wchar_t> buffer(buffer_size);
  if (!GetThreadPreferredUILanguages(kFlags, &num_languages, buffer.data(),
                                     &buffer_size)) {
    return {};
  }
  return SplitMultiString(buffer.data(), buffer_size);
}

// Sets the calling thread's preferred UI languages to the non-empty entries in
// `languages`, or clears them when no non-empty entries remain.
bool SetThreadOwnPreferredUILanguages(
    const std::vector<std::wstring>& languages) {
  std::wstring multi_string;
  for (const std::wstring& language : languages) {
    if (language.empty()) {
      continue;
    }
    multi_string.append(language);
    multi_string.push_back(L'\0');
  }
  if (multi_string.empty()) {
    return SetThreadPreferredUILanguages(0, nullptr, nullptr) != FALSE;
  }
  multi_string.push_back(L'\0');
  ULONG num_languages = 0;
  return SetThreadPreferredUILanguages(MUI_LANGUAGE_NAME, multi_string.c_str(),
                                       &num_languages) != FALSE;
}

std::optional<double> ReadTextScaleFactorFromKey(HKEY root_key,
                                                 const wchar_t* subkey) {
  DWORD scale_percent = 0;
  base::win::RegKey key(root_key, subkey, KEY_QUERY_VALUE);
  if (key.Valid() &&
      key.ReadValueDW(kTextScaleFactorValueName, &scale_percent) ==
          ERROR_SUCCESS &&
      scale_percent > 0) {
    return static_cast<double>(scale_percent) / 100.0;
  }
  return std::nullopt;
}

std::optional<double> QueryRegistryTextScaleFactorForSid(
    const std::optional<std::wstring>& sid) {
  // Resolve the session user's SID via `WTSQueryUserToken()` when privileges
  // permit; once `HKEY_USERS\<sid>` is loaded, treat that hive as authoritative
  // rather than falling through to `.DEFAULT` when `TextScaleFactor` is unset
  // or zero.
  if (sid) {
    base::win::RegKey user_hive(HKEY_USERS, sid->c_str(), KEY_QUERY_VALUE);
    if (user_hive.Valid()) {
      return ReadTextScaleFactorFromKey(user_hive.Handle(),
                                        kAccessibilityRegistryPath);
    }
  }

  // Fall back to `HKEY_CURRENT_USER` when `WTSQueryUserToken()` cannot resolve
  // a loaded user hive—for example, non-SYSTEM processes
  // (`ERROR_PRIVILEGE_NOT_HELD` in It2Me hosts and unit tests) and the
  // pre-login screen (`ERROR_NO_TOKEN`, where `HKEY_CURRENT_USER` maps to
  // `.DEFAULT`).
  return ReadTextScaleFactorFromKey(HKEY_CURRENT_USER,
                                    kAccessibilityRegistryPath);
}

double GetSystemTextScaleFactorForSid(const std::optional<std::wstring>& sid) {
  if (g_text_scale_override_for_testing.has_value()) {
    return std::clamp(*g_text_scale_override_for_testing, kMinTextScaleFactor,
                      kMaxTextScaleFactor);
  }

  if (std::optional<double> reg_scale =
          QueryRegistryTextScaleFactorForSid(sid)) {
    return std::clamp(*reg_scale, kMinTextScaleFactor, kMaxTextScaleFactor);
  }

  // When `TextScaleFactor` is unset in the registry, consult the
  // 96-DPI-normalized system message font height on the interactive window
  // station (`WinSta0`) so custom `Segoe UI` Win32 `MessageFont` sizes (or
  // logon-time Text Zoom when the registry value is absent) are respected.
  NONCLIENTMETRICSW metrics = {};
  metrics.cbSize = sizeof(metrics);
  if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics),
                                 &metrics, 0, USER_DEFAULT_SCREEN_DPI)) {
    return ComputeNonClientMessageFontScale(metrics.lfMessageFont);
  }

  return kMinTextScaleFactor;
}

std::vector<std::wstring> GetSessionUserPreferredUILanguagesForSid(
    const std::optional<std::wstring>& sid) {
  if (g_ui_languages_override_for_testing) {
    return *g_ui_languages_override_for_testing;
  }

  if (!sid) {
    return {};
  }
  std::wstring desktop_key_path = *sid + L"\\" + kDesktopRegistryPath;
  base::win::RegKey desktop_key(HKEY_USERS, desktop_key_path.c_str(),
                                KEY_QUERY_VALUE);
  std::vector<std::wstring> languages;
  if (!desktop_key.Valid() ||
      desktop_key.ReadValues(kPreferredUILanguagesValueName, &languages) !=
          ERROR_SUCCESS) {
    return {};
  }
  // Drop empty segments so they cannot truncate the multi-string passed to
  // `SetThreadPreferredUILanguages()`.
  std::erase_if(languages,
                [](const std::wstring& language) { return language.empty(); });
  return languages;
}

// Callback for `EnumDisplayMonitors()` that collects the virtual-screen
// bounding rectangle of each active physical display.
BOOL CALLBACK EnumMonitorsCallback(HMONITOR monitor,
                                   HDC hdc,
                                   LPRECT rect,
                                   LPARAM data) {
  if (rect) {
    auto* monitor_rects = reinterpret_cast<std::vector<RECT>*>(data);
    monitor_rects->push_back(*rect);
  }
  return TRUE;
}

// Returns the simulated display affinity for `hwnd`, or `std::nullopt` if tests
// do not simulate one for it.
std::optional<DWORD> GetSimulatedAffinity(HWND hwnd) {
  if (!hwnd || !g_simulated_affinity_readback_for_testing.has_value()) {
    return std::nullopt;
  }
  CHECK_IS_TEST();
  if (!g_simulated_affinity_window_class_for_testing.empty()) {
    wchar_t class_name[256] = {};
    if (!GetClassNameW(hwnd, class_name, std::size(class_name)) ||
        g_simulated_affinity_window_class_for_testing != class_name) {
      return std::nullopt;
    }
  }
  return g_simulated_affinity_readback_for_testing;
}

// Calls `SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE)`. If it returns
// false, `GetLastError()` is the error from that call.
bool CallSetWindowDisplayAffinity(HWND hwnd) {
  if (GetSimulatedAffinity(hwnd).has_value()) {
    return true;
  }
  // Clear the thread's last-error code first because Windows APIs are not
  // guaranteed to set it on certain internal failure paths.
  SetLastError(ERROR_SUCCESS);
  return SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE) != FALSE;
}

// Returns true if `hwnd` currently reports `WDA_EXCLUDEFROMCAPTURE` as its
// display affinity, logging the observed affinity otherwise.
bool IsExcludedFromCapture(HWND hwnd) {
  DWORD affinity = WDA_NONE;
  if (std::optional<DWORD> simulated = GetSimulatedAffinity(hwnd)) {
    affinity = *simulated;
  } else if (!GetWindowDisplayAffinity(hwnd, &affinity)) {
    PLOG(ERROR) << "GetWindowDisplayAffinity failed";
    return false;
  }
  if (affinity != WDA_EXCLUDEFROMCAPTURE) {
    LOG(ERROR) << "Window display affinity is " << affinity
               << " instead of WDA_EXCLUDEFROMCAPTURE";
    return false;
  }
  return true;
}

// Outcome of `RetryCaptureExclusionWithoutLayeredStyle()`.
enum class LayeredRetryResult {
  // Capture exclusion was applied, the layered style and attributes were
  // restored, and the restored window still reports `WDA_EXCLUDEFROMCAPTURE`.
  kSucceeded,
  // `SetWindowDisplayAffinity()` failed on the unlayered window, and the
  // layered style and attributes were restored.
  kAffinityFailed,
  // Reading layered attributes before retrying failed, restoring
  // `WS_EX_LAYERED` or its attributes failed, or the restored window no longer
  // reports `WDA_EXCLUDEFROMCAPTURE`. The window must not be shown.
  kRestoreFailed,
};

// On some Windows 10 configurations (e.g. headless test VMs), calling
// `SetWindowDisplayAffinity()` while `WS_EX_LAYERED` is set fails in
// `win32kfull!GreProtectSpriteContent` with `ERROR_NOT_ENOUGH_MEMORY`.
// Temporarily clears `WS_EX_LAYERED` to apply capture exclusion, then restores
// the layered window style and attributes and re-reads the display affinity.
// Sets `*out_error` to the error code from the unlayered
// `SetWindowDisplayAffinity()` call.
LayeredRetryResult RetryCaptureExclusionWithoutLayeredStyle(HWND hwnd,
                                                            LONG_PTR ex_style,
                                                            DWORD* out_error) {
  DCHECK(out_error);
  COLORREF cr_key = 0;
  BYTE alpha = 255;
  DWORD flags = LWA_ALPHA;
  if (!GetLayeredWindowAttributes(hwnd, &cr_key, &alpha, &flags)) {
    PLOG(ERROR) << "GetLayeredWindowAttributes failed before retrying capture "
                   "exclusion";
    return LayeredRetryResult::kRestoreFailed;
  }

  SetWindowLongPtr(hwnd, GWL_EXSTYLE, ex_style & ~WS_EX_LAYERED);
  bool succeeded = CallSetWindowDisplayAffinity(hwnd);
  *out_error = GetLastError();

  // Restore the layered window style and attributes whether or not the call
  // above succeeded. A layered window is not drawn until its attributes are
  // set, so a failed restore would leave the window invisible on the local
  // display.
  // Check the post-condition directly rather than `prev_style == 0 &&
  // GetLastError() != 0`: on Windows 10, `SetWindowLongPtr()` can succeed while
  // leaving a non-zero last-error code when re-adding `WS_EX_LAYERED` to a
  // window whose previous extended style was 0.
  SetLastError(ERROR_SUCCESS);
  SetWindowLongPtr(hwnd, GWL_EXSTYLE, ex_style);
  DWORD style_error = GetLastError();
  if ((GetWindowLongPtr(hwnd, GWL_EXSTYLE) & WS_EX_LAYERED) == 0) {
    if (style_error != ERROR_SUCCESS) {
      SetLastError(style_error);
      PLOG(ERROR) << "Failed to restore WS_EX_LAYERED after retrying capture "
                     "exclusion";
    } else {
      LOG(ERROR) << "Failed to restore WS_EX_LAYERED after retrying capture "
                    "exclusion";
    }
    return LayeredRetryResult::kRestoreFailed;
  }
  if (!SetLayeredWindowAttributes(hwnd, cr_key, alpha, flags)) {
    PLOG(ERROR) << "Failed to restore layered window attributes after retrying "
                   "capture exclusion";
    return LayeredRetryResult::kRestoreFailed;
  }
  if (!succeeded) {
    return LayeredRetryResult::kAffinityFailed;
  }

  // Re-read the display affinity after restoring `WS_EX_LAYERED` rather than
  // assuming the style change preserved it.
  if (!IsExcludedFromCapture(hwnd)) {
    return LayeredRetryResult::kRestoreFailed;
  }
  return LayeredRetryResult::kSucceeded;
}

// Measures the wrapped pixel height of `text` within `max_width` using `font`,
// returning at least `min_height` when `text` is non-empty.
int MeasureWrappedTextHeight(HDC dc,
                             HFONT font,
                             std::wstring_view text,
                             int max_width,
                             int min_height,
                             UINT draw_text_flags) {
  if (text.empty()) {
    return 0;
  }
  if (!dc || !font || max_width <= 0) {
    return min_height;
  }
  base::win::ScopedSelectObject select_font(dc, font);
  RECT calc_rect = {0, 0, max_width, 0};
  if (DrawTextW(dc, text.data(), static_cast<int>(text.size()), &calc_rect,
                draw_text_flags | DT_CALCRECT)) {
    return std::max(min_height,
                    static_cast<int>(calc_rect.bottom - calc_rect.top));
  }
  return min_height;
}

}  // namespace

int ScaleForDpi(int value, UINT dpi) {
  return MulDiv(value, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
}

double ComputeNonClientMessageFontScale(const LOGFONTW& message_font) {
  // Only interpret negative `lfHeight` values (character height). Positive
  // values specify cell height (character height + internal leading) and would
  // overestimate relative to `kDefaultSystemMessageFontHeightPx`.
  if (message_font.lfHeight >= 0) {
    return kMinTextScaleFactor;
  }

  // `kDefaultSystemMessageFontHeightPx` (12px) assumes Windows' default 9pt
  // `Segoe UI` baseline (`kDefaultSystemMessageFontFaceName`) at 96 DPI. Guard
  // against locales or OEM images configured with a different default
  // `lfMessageFont` typeface whose baseline height at 100% scale may exceed
  // 12px.
  base::span<const wchar_t> face(message_font.lfFaceName);
  std::wstring_view face_name(
      face.data(),
      static_cast<size_t>(std::ranges::find(face, L'\0') - face.begin()));
  if (!base::EqualsCaseInsensitiveASCII(face_name,
                                        kDefaultSystemMessageFontFaceName)) {
    return kMinTextScaleFactor;
  }

  double raw_scale =
      static_cast<double>(-static_cast<int64_t>(message_font.lfHeight)) /
      kDefaultSystemMessageFontHeightPx;
  return std::clamp(raw_scale, kMinTextScaleFactor, kMaxTextScaleFactor);
}

int ScaleForDpiAndTextScale(int value, UINT dpi, double text_scale) {
  if (dpi == 0) {
    dpi = USER_DEFAULT_SCREEN_DPI;
  }
  double clamped_scale =
      std::clamp(text_scale, kMinTextScaleFactor, kMaxTextScaleFactor);
  return std::max(1, base::ClampRound(value * static_cast<double>(dpi) *
                                      clamped_scale / USER_DEFAULT_SCREEN_DPI));
}

base::AutoReset<std::optional<double>> ScopedOverrideTextScaleFactorForTesting(
    double text_scale) {
  return base::AutoReset<std::optional<double>>(
      &g_text_scale_override_for_testing, text_scale);
}

SessionUserDisplaySettings GetSessionUserDisplaySettings() {
  std::optional<std::wstring> sid;
  if (!g_text_scale_override_for_testing.has_value() ||
      !g_ui_languages_override_for_testing) {
    sid = GetSessionUserSid();
  }
  return {
      .text_scale = GetSystemTextScaleFactorForSid(sid),
      .preferred_ui_languages = GetSessionUserPreferredUILanguagesForSid(sid),
  };
}

base::AutoReset<const std::vector<std::wstring>*>
ScopedOverrideSessionUserPreferredUILanguagesForTesting(
    const std::vector<std::wstring>* languages) {
  CHECK(languages);
  return base::AutoReset<const std::vector<std::wstring>*>(
      &g_ui_languages_override_for_testing, languages);
}

ScopedThreadPreferredUILanguages::ScopedThreadPreferredUILanguages(
    const std::vector<std::wstring>& languages) {
  if (languages.empty()) {
    return;
  }
  previous_languages_ = GetThreadOwnPreferredUILanguages();
  applied_ = SetThreadOwnPreferredUILanguages(languages);
  if (!applied_) {
    PLOG(WARNING) << "SetThreadPreferredUILanguages failed";
  }
}

ScopedThreadPreferredUILanguages::~ScopedThreadPreferredUILanguages() {
  if (applied_ && !SetThreadOwnPreferredUILanguages(previous_languages_)) {
    PLOG(WARNING) << "Failed to restore thread preferred UI languages";
  }
}

UINT GetMonitorDpi(HMONITOR monitor, HWND hwnd) {
  if (monitor) {
    UINT dpi_x = USER_DEFAULT_SCREEN_DPI;
    UINT dpi_y = USER_DEFAULT_SCREEN_DPI;
    if (SUCCEEDED(
            GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y)) &&
        dpi_x > 0) {
      return dpi_x;
    }
  }
  if (hwnd) {
    UINT window_dpi = GetDpiForWindow(hwnd);
    if (window_dpi > 0) {
      return window_dpi;
    }
  }
  return USER_DEFAULT_SCREEN_DPI;
}

UINT GetDialogTemplateDpi(HWND dialog) {
  if (g_dialog_template_dpi_override_for_testing.has_value()) {
    return *g_dialog_template_dpi_override_for_testing;
  }

  // Per-Monitor (V1) dialogs are laid out at the process's system DPI, while
  // `GetDpiForWindow()` reports the monitor's DPI. `remoting_desktop.exe`
  // declares PMv1 (`dpi_aware.manifest`). System-aware dialogs also lay out at
  // the system DPI, Per-Monitor V2 dialogs at their monitor's DPI, and unaware
  // dialogs at 96 DPI—all of which `GetDpiForWindow()` already returns
  // regardless of the calling thread's awareness context.
  DPI_AWARENESS_CONTEXT context =
      dialog ? GetWindowDpiAwarenessContext(dialog) : nullptr;
  if (context && AreDpiAwarenessContextsEqual(
                     context, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE)) {
    // `GetDpiForSystem()` (Windows 10 1607) returns the system DPI for the
    // calling thread, which shares `dialog`'s awareness context because
    // dialogs are created and used on the same thread.
    UINT system_dpi = GetDpiForSystem();
    if (system_dpi > 0) {
      return system_dpi;
    }
  }

  UINT window_dpi = dialog ? GetDpiForWindow(dialog) : 0;
  return window_dpi > 0 ? window_dpi : USER_DEFAULT_SCREEN_DPI;
}

base::AutoReset<std::optional<UINT>> ScopedOverrideDialogTemplateDpiForTesting(
    UINT dpi) {
  return base::AutoReset<std::optional<UINT>>(
      &g_dialog_template_dpi_override_for_testing, dpi);
}

bool IsHighContrastEnabled() {
  HIGHCONTRASTW hc = {};
  hc.cbSize = sizeof(hc);
  if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0)) {
    return (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
  }
  return false;
}

bool ApplyCaptureExclusion(HWND hwnd) {
  LONG_PTR ex_style = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
  bool is_layered = (ex_style & WS_EX_LAYERED) != 0;
  bool force_retry =
      g_force_layered_capture_exclusion_retry_for_testing && is_layered;

  DWORD error = ERROR_NOT_ENOUGH_MEMORY;
  if (!force_retry) {
    if (CallSetWindowDisplayAffinity(hwnd)) {
      // Confirm the affinity on the window in its current (possibly layered)
      // state. A mismatch is never masked by the testing override.
      return IsExcludedFromCapture(hwnd);
    }
    error = GetLastError();
  }

  if (error == ERROR_NOT_ENOUGH_MEMORY && is_layered) {
    switch (RetryCaptureExclusionWithoutLayeredStyle(hwnd, ex_style, &error)) {
      case LayeredRetryResult::kSucceeded:
        return true;
      case LayeredRetryResult::kRestoreFailed:
        // Never masked by the testing override: the window may be locally
        // invisible or capturable.
        return false;
      case LayeredRetryResult::kAffinityFailed:
        break;
    }
  }

  SetLastError(error);
  PLOG(ERROR) << "SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE) failed";

  if (g_allow_capture_exclusion_failure_for_testing &&
      (error == ERROR_INVALID_PARAMETER || error == ERROR_NOT_SUPPORTED ||
       error == ERROR_ACCESS_DENIED)) {
    CHECK_IS_TEST();
    return true;
  }
  return false;
}

base::AutoReset<bool> ScopedAllowCaptureExclusionFailureForTesting() {
  return base::AutoReset<bool>(&g_allow_capture_exclusion_failure_for_testing,
                               true);
}

base::AutoReset<bool> ScopedForceLayeredCaptureExclusionRetryForTesting() {
  return base::AutoReset<bool>(
      &g_force_layered_capture_exclusion_retry_for_testing, true);
}

base::AutoReset<std::optional<DWORD>>
ScopedSimulateCaptureExclusionAffinityReadbackForTesting(DWORD affinity) {
  return base::AutoReset<std::optional<DWORD>>(
      &g_simulated_affinity_readback_for_testing, affinity);
}

base::AutoReset<std::wstring_view>
ScopedLimitSimulatedAffinityToWindowClassForTesting(
    std::wstring_view window_class) {
  CHECK(!window_class.empty());
  return base::AutoReset<std::wstring_view>(
      &g_simulated_affinity_window_class_for_testing, window_class);
}

bool RegisterDisconnectHotKey(HWND hwnd) {
  if (!hwnd) {
    SetLastError(ERROR_INVALID_WINDOW_HANDLE);
    return false;
  }
  if (g_hotkey_registration_override_for_testing.has_value()) {
    if (!*g_hotkey_registration_override_for_testing) {
      SetLastError(ERROR_HOTKEY_ALREADY_REGISTERED);
    }
    return *g_hotkey_registration_override_for_testing;
  }
  return RegisterHotKey(hwnd, kDisconnectHotkeyId, MOD_ALT | MOD_CONTROL,
                        VK_ESCAPE) != FALSE;
}

void UnregisterDisconnectHotKey(HWND hwnd) {
  if (!hwnd) {
    return;
  }
  if (g_hotkey_unregister_count_for_testing) {
    ++(*g_hotkey_unregister_count_for_testing);
  }
  if (g_hotkey_registration_override_for_testing.has_value()) {
    return;
  }
  UnregisterHotKey(hwnd, kDisconnectHotkeyId);
}

base::AutoReset<std::optional<bool>> ScopedOverrideHotKeyRegistrationForTesting(
    bool succeed) {
  return base::AutoReset<std::optional<bool>>(
      &g_hotkey_registration_override_for_testing, succeed);
}

base::AutoReset<int*> ScopedCountHotKeyUnregistrationsForTesting(int* count) {
  CHECK(count);
  return base::AutoReset<int*>(&g_hotkey_unregister_count_for_testing, count);
}

std::vector<RECT> GetActiveMonitorRects() {
  if (g_monitor_rects_override_for_testing) {
    CHECK_IS_TEST();
    return *g_monitor_rects_override_for_testing;
  }

  std::vector<RECT> monitor_rects;
  EnumDisplayMonitors(nullptr, nullptr, &EnumMonitorsCallback,
                      reinterpret_cast<LPARAM>(&monitor_rects));
  if (monitor_rects.empty()) {
    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vw <= 0 || vh <= 0) {
      vx = 0;
      vy = 0;
      vw = GetSystemMetrics(SM_CXSCREEN);
      vh = GetSystemMetrics(SM_CYSCREEN);
    }
    if (vw > 0 && vh > 0) {
      RECT virtual_rect = {vx, vy, vx + vw, vy + vh};
      monitor_rects.push_back(virtual_rect);
    }
  }
  return monitor_rects;
}

base::AutoReset<const std::vector<RECT>*>
ScopedOverrideActiveMonitorRectsForTesting(const std::vector<RECT>* rects) {
  CHECK(rects);
  return base::AutoReset<const std::vector<RECT>*>(
      &g_monitor_rects_override_for_testing, rects);
}

bool GetWindowTextString(HWND hwnd, std::wstring* text) {
  DCHECK(text);
  int length = GetWindowTextLengthW(hwnd);
  if (length <= 0) {
    return false;
  }

  std::wstring buffer(static_cast<size_t>(length) + 1, L'\0');
  int copied = GetWindowTextW(hwnd, buffer.data(), length + 1);
  if (copied <= 0) {
    return false;
  }

  buffer.resize(static_cast<size_t>(copied));
  *text = std::move(buffer);
  return true;
}

bool GetControlTextWidth(HWND control,
                         std::wstring_view text,
                         bool is_rtl,
                         LONG* width) {
  DCHECK(width);
  if (text.empty()) {
    return false;
  }

  RECT rect = {0, 0, 0, 0};
  base::win::ScopedGetDC dc(control);
  if (!dc) {
    return false;
  }

  HFONT font = reinterpret_cast<HFONT>(SendMessage(control, WM_GETFONT, 0, 0));
  std::optional<base::win::ScopedSelectObject> select_font;
  if (font) {
    select_font.emplace(dc, font);
  }

  UINT flags = DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX;
  if (is_rtl) {
    flags |= DT_RTLREADING;
  }
  if (!DrawTextW(dc, text.data(), static_cast<int>(text.size()), &rect,
                 flags)) {
    return false;
  }

  *width = rect.right - rect.left;
  return true;
}

bool MeasureControlWrappedText(HWND control,
                               std::wstring_view text,
                               bool is_rtl,
                               LONG max_width,
                               SIZE* text_size) {
  DCHECK(text_size);
  if (!control || text.empty() || max_width <= 0) {
    return false;
  }

  base::win::ScopedGetDC dc(control);
  if (!dc) {
    return false;
  }

  HFONT font = reinterpret_cast<HFONT>(SendMessage(control, WM_GETFONT, 0, 0));
  std::optional<base::win::ScopedSelectObject> select_font;
  if (font) {
    select_font.emplace(dc, font);
  }

  RECT rect = {0, 0, max_width, 0};
  UINT flags = DT_CALCRECT | DT_WORDBREAK | DT_EXTERNALLEADING | DT_NOPREFIX;
  if (is_rtl) {
    flags |= DT_RTLREADING;
  }
  if (!DrawTextW(dc, text.data(), static_cast<int>(text.size()), &rect,
                 flags)) {
    return false;
  }

  text_size->cx = rect.right - rect.left;
  text_size->cy = rect.bottom - rect.top;
  return true;
}

std::wstring LoadModuleString(UINT resource_id) {
  const wchar_t* string_ptr = nullptr;
  int length = LoadStringW(CURRENT_MODULE(), resource_id,
                           reinterpret_cast<wchar_t*>(&string_ptr), 0);
  if (length > 0 && string_ptr) {
    return std::wstring(string_ptr, static_cast<size_t>(length));
  }
  return std::wstring();
}

base::win::ScopedGDIObject<HFONT> CreateOverlayFont(int pixel_height,
                                                    LONG weight) {
  NONCLIENTMETRICSW metrics = {};
  metrics.cbSize = sizeof(metrics);
  LOGFONTW logfont = {};
  if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics,
                            0)) {
    logfont = metrics.lfMessageFont;
  } else {
    base::wcslcpy(logfont.lfFaceName, kFallbackFontName);
  }
  logfont.lfHeight = -std::abs(pixel_height);
  logfont.lfWidth = 0;
  logfont.lfEscapement = 0;
  logfont.lfOrientation = 0;
  logfont.lfWeight = weight;
  logfont.lfItalic = FALSE;
  logfont.lfUnderline = FALSE;
  logfont.lfStrikeOut = FALSE;
  logfont.lfCharSet = DEFAULT_CHARSET;
  logfont.lfQuality = CLEARTYPE_QUALITY;
  return base::win::ScopedGDIObject<HFONT>(CreateFontIndirectW(&logfont));
}

UINT GetBackdropDrawTextFlags(bool is_rtl) {
  UINT flags = DT_CENTER | DT_WORDBREAK | DT_EDITCONTROL | DT_EXTERNALLEADING |
               DT_NOPREFIX;
  if (is_rtl) {
    flags |= DT_RTLREADING;
  }
  return flags;
}

BackdropContentLayout ComputeBackdropContentLayout(HDC dc,
                                                   int client_width,
                                                   int client_height,
                                                   UINT dpi,
                                                   double text_scale,
                                                   bool is_rtl,
                                                   BackdropTextBlock title,
                                                   BackdropTextBlock body,
                                                   BackdropTextBlock hint) {
  if (dpi == 0) {
    dpi = USER_DEFAULT_SCREEN_DPI;
  }

  BackdropContentLayout layout;
  layout.draw_text_flags = GetBackdropDrawTextFlags(is_rtl);
  // Keep vertical spacing and icon size DPI-only so enlarged accessibility text
  // preserves screen space rather than compounding margins.
  int spacing = ScaleForDpi(kBaseVerticalSpacing, dpi);
  layout.icon_size = ScaleForDpi(kBaseIconSize, dpi);

  int center_x = client_width / 2;
  int center_y = client_height / 2;
  layout.max_text_width = std::max(
      1, (client_width * kMaxTextWidthNumerator) / kMaxTextWidthDenominator);
  layout.text_left = center_x - layout.max_text_width / 2;
  layout.text_right = layout.text_left + layout.max_text_width;

  // Use the unpadded scaled font pixel size as the fallback minimum height for
  // each non-empty block so single-line and multi-line sharing messages
  // maintain a uniform `spacing / 2` visual gap above `hint.text`.
  layout.title_height = MeasureWrappedTextHeight(
      dc, title.font, title.text, layout.max_text_width,
      ScaleForDpiAndTextScale(kBaseTitleFontSize, dpi, text_scale),
      layout.draw_text_flags);
  layout.body_height = MeasureWrappedTextHeight(
      dc, body.font, body.text, layout.max_text_width,
      ScaleForDpiAndTextScale(kBaseBodyFontSize, dpi, text_scale),
      layout.draw_text_flags);
  layout.hint_height = MeasureWrappedTextHeight(
      dc, hint.font, hint.text, layout.max_text_width,
      ScaleForDpiAndTextScale(kBaseHintFontSize, dpi, text_scale),
      layout.draw_text_flags);
  layout.hint_gap =
      (layout.body_height > 0 && layout.hint_height > 0) ? (spacing / 2) : 0;
  layout.below_center_height =
      layout.body_height + layout.hint_gap + layout.hint_height;

  int title_bottom = center_y - spacing;
  int icon_top =
      title_bottom - layout.title_height - spacing - layout.icon_size;
  if (client_height > 0 && icon_top < spacing) {
    int shift_down = spacing - icon_top;
    icon_top = spacing;
    title_bottom += shift_down;
    center_y += shift_down;
  }

  layout.icon_left = center_x - layout.icon_size / 2;
  layout.icon_top = icon_top;
  layout.title_bottom = title_bottom;
  layout.title_top = title_bottom - layout.title_height;
  layout.center_y = center_y;
  layout.body_top = center_y;
  layout.hint_top = center_y + layout.body_height + layout.hint_gap;
  return layout;
}

}  // namespace remoting
