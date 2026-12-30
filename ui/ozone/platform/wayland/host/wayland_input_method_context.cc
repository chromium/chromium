// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/wayland_input_method_context.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/debug/dump_without_crashing.h"
#include "base/environment.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/i18n/char_iterator.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/weak_ptr.h"
#include "base/nix/xdg_util.h"
#include "base/notimplemented.h"
#include "base/strings/cstring_view.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_offset_string_conversions.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/strings/utf_string_conversions.h"
#include "ui/base/ime/composition_text.h"
#include "ui/base/ime/ime_text_span.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/ime/text_input_flags.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_keyboard_layout.h"
#include "ui/events/keycodes/keyboard_code_conversion.h"
#include "ui/events/ozone/events_ozone.h"
#include "ui/events/ozone/layout/keyboard_layout_engine.h"
#include "ui/events/ozone/layout/keyboard_layout_engine_manager.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/range/range.h"
#include "ui/ozone/common/features.h"
#include "ui/ozone/platform/wayland/common/wayland_switches.h"
#include "ui/ozone/platform/wayland/common/wayland_util.h"
#include "ui/ozone/platform/wayland/host/span_style.h"
#include "ui/ozone/platform/wayland/host/wayland_connection.h"
#include "ui/ozone/platform/wayland/host/wayland_seat.h"
#include "ui/ozone/platform/wayland/host/wayland_window.h"

#if BUILDFLAG(USE_XKBCOMMON)
#include <xkbcommon/xkbcommon-keysyms.h>

#include "ui/events/ozone/layout/xkb/xkb_keyboard_layout_engine.h"
#endif

namespace ui {
namespace {

// Only enable the preedit string for sequence mode (i.e. when using dead keys
// or the Compose key) on Linux ozone/wayland (see b/220370007).
constexpr CharacterComposer::PreeditStringMode kPreeditStringMode =
    CharacterComposer::PreeditStringMode::kAlwaysEnabled;

std::optional<size_t> OffsetFromUTF8Offset(std::string_view text,
                                           uint32_t offset) {
  if (offset > text.length())
    return std::nullopt;

  std::u16string converted;
  if (!base::UTF8ToUTF16(text.substr(0, offset), &converted)) {
    return std::nullopt;
  }

  return converted.size();
}

bool IsImeEnabled() {
  base::CommandLine* cmd_line = base::CommandLine::ForCurrentProcess();
  // We do not expect both switches are set at the same time.
  CHECK(!cmd_line->HasSwitch(switches::kEnableWaylandIme) ||
            !cmd_line->HasSwitch(switches::kDisableWaylandIme),
        base::NotFatalUntil::M163);
  // Force enable/disable wayland IMEs, when explictly specified via commandline
  // arguments.
  if (cmd_line->HasSwitch(switches::kEnableWaylandIme))
    return true;
  if (cmd_line->HasSwitch(switches::kDisableWaylandIme))
    return false;
  if (base::FeatureList::IsEnabled(features::kWaylandTextInputV3)) {
    return true;
  }
  // Do not enable wayland IME by default.
  return false;
}

// Returns the biggest range that is included in the |range|,
// but whose start/end points are at the UTF-8 boundary.
// If the given range is bigger than the given text_utf8,
// it will be trimmed to the text_utf8 size.
gfx::Range AdjustUtf8Alignment(std::string_view text_utf8, gfx::Range range) {
  // Truncate the text to fit into the wayland message size and adjust indices
  // of |selection_range|. Since the text is in UTF8 form, we need to adjust
  // the text and selection range positions where all characters are valid.
  //
  // TODO(crbug.com/40184185): We should use base::i18n::BreakIterator
  // to get the offsets and convert it into UTF8 form instead of using
  // UTF8CharIterator.
  base::i18n::UTF8CharIterator iter(text_utf8);
  while (iter.array_pos() < range.start()) {
    iter.Advance();
  }
  size_t adjusted_start = iter.array_pos();
  size_t adjusted_end = adjusted_start;
  while (iter.array_pos() <= range.end()) {
    adjusted_end = iter.array_pos();
    if (!iter.Advance()) {
      break;
    }
  }
  return {adjusted_start, adjusted_end};
}

struct OffsetText {
  std::string text;
  size_t offset;
};

// Trims surrounding text for standard text_input. There is the limit of length
// of the surrounding text, which is 4000 bytes. This gives it a try to keep
// the surrounding text around the selection with respecting UTF-8 boundary.
// Returns the trimmed string and UTF-8 offset.
std::optional<OffsetText> TrimSurroundingTextForStandard(
    std::string_view text_utf8,
    gfx::Range selection_utf8) {
  // The text length for set_surrounding_text can not be longer than the maximum
  // length of wayland messages. The maximum length of the text is explicitly
  // specified as 4000 in the protocol spec of text-input-unstable-v3.
  static constexpr size_t kWaylandMessageDataMaxLength = 4000;

  // If the selection range in UTF8 form is longer than the maximum length of
  // wayland messages, skip sending set_surrounding_text requests.
  if (selection_utf8.length() > kWaylandMessageDataMaxLength) {
    return std::nullopt;
  }

  if (text_utf8.size() <= kWaylandMessageDataMaxLength) {
    // We separate this case to run the function simpler and faster since this
    // condition is satisfied in most cases.
    return OffsetText{std::string(text_utf8), 0u};
  }

  // If the text in UTF8 form is longer than the maximum length of wayland
  // messages while the selection range in UTF8 form is not, truncate the text
  // into the limitation and adjust indices of |selection_range|.

  // Decide where to start. The truncated text should be around the selection
  // range. We choose a text whose center point is same to the center of the
  // selection range unless this chosen text is shorter than the maximum
  // length of wayland messages because of the original text position.
  uint32_t selection_range_utf8_center =
      selection_utf8.start() + selection_utf8.length() / 2;
  // The substring starting with |start_index| might be invalid as UTF8.
  size_t start_index;
  if (selection_range_utf8_center <= kWaylandMessageDataMaxLength / 2) {
    // The selection range is near enough to the start point of original text.
    start_index = 0;
  } else if (text_utf8.size() - selection_range_utf8_center <
             kWaylandMessageDataMaxLength / 2) {
    // The selection range is near enough to the end point of original text.
    start_index = text_utf8.size() - kWaylandMessageDataMaxLength;
  } else {
    // Choose a text whose center point is same to the center of the selection
    // range.
    start_index =
        selection_range_utf8_center - kWaylandMessageDataMaxLength / 2;
  }

  gfx::Range truncated_range = AdjustUtf8Alignment(
      text_utf8,
      gfx::Range(start_index, start_index + kWaylandMessageDataMaxLength));

  return OffsetText{std::string(text_utf8.substr(truncated_range.start(),
                                                 truncated_range.length())),
                    truncated_range.start()};
}

class WaylandInputMethodContextV1Client : public ZwpTextInputV1Client {
 public:
  explicit WaylandInputMethodContextV1Client(WaylandInputMethodContext* context)
      : context_(context) {}

  void OnPreeditString(std::string_view text,
                       const std::vector<SpanStyle>& spans,
                       const gfx::Range& preedit_cursor) override {
    context_->OnPreeditString(text, spans, preedit_cursor);
  }

  void OnCommitString(std::string_view text) override {
    context_->OnCommitString(text);
  }

  void OnCursorPosition(int32_t index, int32_t anchor) override {
    context_->OnCursorPosition(index, anchor);
  }

  void OnDeleteSurroundingText(int32_t index, uint32_t length) override {
    context_->OnDeleteSurroundingTextRelativeToCursor(index, length);
  }

  void OnKeysym(uint32_t key,
                uint32_t state,
                uint32_t modifiers,
                uint32_t time) override {
    context_->OnKeysym(key, state, modifiers, time);
  }

  void OnInputPanelState(uint32_t state) override {
    context_->OnInputPanelState(state);
  }

  void OnModifiersMap(std::vector<std::string> map) override {
    context_->OnModifiersMap(std::move(map));
  }

 private:
  raw_ptr<WaylandInputMethodContext> context_;
};

class WaylandInputmethodContextV3Client : public ZwpTextInputV3Client {
 public:
  explicit WaylandInputmethodContextV3Client(WaylandInputMethodContext* context)
      : context_(context) {}

  void OnPreeditString(std::string_view text,
                       const std::vector<SpanStyle>& spans,
                       const gfx::Range& preedit_cursor) override {
    context_->OnPreeditString(text, spans, preedit_cursor);
  }

  void OnCommitString(std::string_view text) override {
    context_->OnCommitString(text);
  }

  void OnDeleteSurroundingText(uint32_t before_length,
                               uint32_t after_length) override {
    context_->OnDeleteSurroundingTextAroundCursor(before_length, after_length);
  }

  void OnInputEventsApplied() override {
    context_->SendPredictedSurroundingText();
  }

 private:
  raw_ptr<WaylandInputMethodContext> context_;
};

}  // namespace

bool ShouldComposeCedillaForDeadAcuteC(base::Environment& env) {
  if (!base::FeatureList::IsEnabled(kWaylandCedillaCompose)) {
    return false;
  }

  // GTK_IM_MODULE and QT_IM_MODULE may list several modules separated by
  // colons; the first available one is used.
  static constexpr base::cstring_view kImModuleVars[] = {"GTK_IM_MODULE",
                                                         "QT_IM_MODULE"};
  for (base::cstring_view var : kImModuleVars) {
    std::string value = env.GetVar(var).value_or(std::string());
    std::vector<std::string_view> modules = base::SplitStringPiece(
        value, ":", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
    if (!modules.empty() && modules.front() == "cedilla") {
      return true;
    }
  }

  // GTK uses the pt_BR Compose table, which maps Dead<acute> + c to c with
  // cedilla, for pt_BR locales. Use the same precedence as setlocale() for
  // LC_CTYPE.
  static constexpr base::cstring_view kLocaleVars[] = {"LC_ALL", "LC_CTYPE",
                                                       "LANG"};
  for (base::cstring_view var : kLocaleVars) {
    std::optional<std::string> locale = env.GetVar(var);
    if (locale && !locale->empty()) {
      return base::StartsWith(*locale, "pt_BR",
                              base::CompareCase::INSENSITIVE_ASCII);
    }
  }
  return false;
}

WaylandInputMethodContext::WaylandInputMethodContext(
    WaylandConnection* connection,
    WaylandKeyboard::Delegate* key_delegate,
    LinuxInputMethodContextDelegate* ime_delegate)
    : connection_(connection),
      key_delegate_(key_delegate),
      ime_delegate_(ime_delegate),
      window_(connection_->window_manager()
                  ->GetWindow(ime_delegate_->GetClientWindowKey())
                  ->AsWeakPtr()),
      text_input_v1_(nullptr),
      character_composer_(kPreeditStringMode) {
  const bool cedilla =
      ShouldComposeCedillaForDeadAcuteC(*base::Environment::Create());
  character_composer_.set_dead_acute_c_produces_cedilla(cedilla);
#if BUILDFLAG(USE_XKBCOMMON)
  xkb_composer_.set_dead_acute_c_produces_cedilla(cedilla);
#endif
  window_->set_focus_client(this);
  Init();
#if BUILDFLAG(USE_XKBCOMMON)
  if (IsWaylandXkbComposeEnabled()) {
    XkbComposer::LoadDefaultComposeTable();
  }
#endif
}

WaylandInputMethodContext::~WaylandInputMethodContext() {
  if (text_input_v3_) {
    text_input_v3_->OnClientDestroyed(text_input_v3_client_.get());
  } else if (text_input_v1_) {
    DismissVirtualKeyboard();
    text_input_v1_->OnClientDestroyed(text_input_v1_client_.get());
  }
  if (window_) {
    window_->set_focus_client(nullptr);
  }
}

void WaylandInputMethodContext::CreateTextInput() {
  // Can be specified as value for --wayland-ime-version to use text-input-v1 or
  // text-input-v3.
  constexpr char kWaylandTextInputVersion1[] = "1";
  constexpr char kWaylandTextInputVersion3[] = "3";

  const auto* cmd_line = base::CommandLine::ForCurrentProcess();
  const std::string version_from_cmd_line =
      cmd_line->GetSwitchValueASCII(switches::kWaylandTextInputVersion);
  const bool enable_using_cmd_line_version =
      cmd_line->HasSwitch(switches::kEnableWaylandIme) &&
      !version_from_cmd_line.empty();

  if (enable_using_cmd_line_version &&
      version_from_cmd_line == kWaylandTextInputVersion1) {
    text_input_v1_ = connection_->EnsureTextInputV1();
    text_input_v1_client_ =
        std::make_unique<WaylandInputMethodContextV1Client>(this);
  } else if (base::FeatureList::IsEnabled(features::kWaylandTextInputV3) ||
             enable_using_cmd_line_version) {
    if (!version_from_cmd_line.empty() &&
        version_from_cmd_line != kWaylandTextInputVersion3) {
      LOG(WARNING) << "--wayland-text-input-version should have a value of "
                      "either 1 or 3 and "
                      "--enable-wayland-ime should be present. Defaulting to "
                      "text-input-v3.";
    }
    text_input_v3_ = connection_->EnsureTextInputV3();
    text_input_v3_client_ =
        std::make_unique<WaylandInputmethodContextV3Client>(this);
  }
}

void WaylandInputMethodContext::Init() {
  desktop_environment_ =
      base::nix::GetDesktopEnvironment(base::Environment::Create().get());
  bool use_ozone_wayland_ime = IsImeEnabled();
  // If text input instance is not created then all ime context operations
  // are noop. This option is because in some environments someone might not
  // want to enable ime/virtual keyboard even if it's available.
  if (!use_ozone_wayland_ime || text_input_v3_ || text_input_v1_) {
    return;
  }

  CreateTextInput();
  CHECK(!(text_input_v3_ && text_input_v1_))
      << "Both text-input-v1 and text-input-v3 used at the same time.";
}

void WaylandInputMethodContext::SetTextInputV1ForTesting(
    ZwpTextInputV1* text_input_v1) {
  text_input_v1_ = std::move(text_input_v1);
  if (!text_input_v1_client_) {
    text_input_v1_client_ =
        std::make_unique<WaylandInputMethodContextV1Client>(this);
  }
  text_input_v1_->SetClient(text_input_v1_client_.get());
  text_input_v3_ = nullptr;
}

void WaylandInputMethodContext::SetTextInputV3ForTesting(
    ZwpTextInputV3* text_input_v3) {
  text_input_v3_ = std::move(text_input_v3);
  if (!text_input_v3_client_) {
    text_input_v3_client_ =
        std::make_unique<WaylandInputmethodContextV3Client>(this);
  }
  text_input_v3_->SetClient(text_input_v3_client_.get());
  text_input_v1_ = nullptr;
}

bool WaylandInputMethodContext::DispatchKeyEvent(const KeyEvent& key_event) {
  if (key_event.type() != EventType::kKeyPressed) {
    return false;
  }

  // Consume all peek key event.
  if (IsPeekKeyEvent(key_event))
    return true;

  // This is the fallback key event which was not consumed by IME.
  // So, process it inside Chrome.
#if BUILDFLAG(USE_XKBCOMMON)
  // CharacterComposer keeps handling Ctrl+Shift+U hex input, sequences it
  // already started, and keys until the XKB compose table has loaded.
  if (IsWaylandXkbComposeEnabled() &&
      character_composer_.preedit_string().empty() &&
      (xkb_composer_.is_composing() ||
       !CharacterComposer::IsHexModeStartKey(key_event)) &&
      xkb_composer_.EnsureInitialized()) {
    const KeyboardLayoutEngine* layout_engine =
        KeyboardLayoutEngineManager::GetKeyboardLayoutEngine();
    std::optional<uint32_t> keysym =
        layout_engine
            ? layout_engine->LookupKeysym(key_event.code(), key_event.flags())
            : std::nullopt;
    if (keysym.has_value() || xkb_composer_.is_composing()) {
      const bool had_preedit = !xkb_composer_.preedit_string().empty();
      if (!xkb_composer_.FilterKeyPress(keysym.value_or(XKB_KEY_NoSymbol),
                                        key_event.flags())) {
        return MaybeCommitNonBmpCharacter(key_event);
      }
      const std::u16string& composed = xkb_composer_.composed_character();
      if (!composed.empty()) {
        surrounding_text_tracker_.OnInsertText(
            composed,
            TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
        ime_delegate_->OnCommit(composed);
      }
      const std::u16string& preedit = xkb_composer_.preedit_string();
      if (had_preedit || !preedit.empty()) {
        UpdatePreeditText(preedit);
      }
      return true;
    }
  }
#endif

  if (!character_composer_.FilterKeyPress(key_event)) {
    return MaybeCommitNonBmpCharacter(key_event);
  }

  // CharacterComposer consumed the key event. Update the composition text.
  UpdatePreeditText(character_composer_.preedit_string());
  auto composed = character_composer_.composed_character();
  if (!composed.empty())
    ime_delegate_->OnCommit(composed);
  return true;
}

bool WaylandInputMethodContext::MaybeCommitNonBmpCharacter(
    const KeyEvent& key_event) {
  // A keysym may map to a character outside the BMP (e.g. an XKB layout with
  // U1F642). KeyEvent can only carry BMP characters, so commit such a
  // character as text, like GtkIMContextSimple does on X11. Leave key
  // combinations with Ctrl, Alt or Meta to accelerators.
  if (key_event.flags() & (EF_CONTROL_DOWN | EF_ALT_DOWN | EF_COMMAND_DOWN)) {
    return false;
  }
  const DomKey dom_key = key_event.GetDomKey();
  if (!dom_key.IsCharacter()) {
    return false;
  }
  const base_icu::UChar32 character = dom_key.ToCharacter();
  if (character <= 0xFFFF || !base::IsValidCodepoint(character)) {
    return false;
  }
  std::u16string text;
  base::WriteUnicodeCharacter(character, &text);
  surrounding_text_tracker_.OnInsertText(
      text, TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  ime_delegate_->OnCommit(text);
  return true;
}

bool WaylandInputMethodContext::IsPeekKeyEvent(const KeyEvent& key_event) {
  return !(GetKeyboardImeFlags(key_event) & kPropertyKeyboardImeIgnoredFlag);
}

void WaylandInputMethodContext::UpdatePreeditText(
    const std::u16string& preedit_text) {
  CompositionText preedit;
  preedit.text = preedit_text;
  auto length = preedit.text.size();

  preedit.selection = gfx::Range(length);
  preedit.ime_text_spans.push_back(ImeTextSpan(
      ImeTextSpan::Type::kComposition, 0, length, ImeTextSpan::Thickness::kThin,
      ImeTextSpan::UnderlineStyle::kSolid, SK_ColorTRANSPARENT));
  surrounding_text_tracker_.OnSetCompositionText(preedit);
  ime_delegate_->OnPreeditChanged(preedit);
}

void WaylandInputMethodContext::Reset() {
  character_composer_.Reset();
#if BUILDFLAG(USE_XKBCOMMON)
  xkb_composer_.Reset();
#endif
  // TODO(b/269964109): In ChromeOS, 'reset' means to reset the composition
  // only, excluding surrounding text etc. In Wayland, text-input-v1 doesn't
  // define what state is reset in a 'reset' call. However, based on the
  // description in text-input-v3, the state likely includes the surrounding
  // text. Therefore, the call below is likely not compliant with Wayland's
  // intentions. Introduce a dedicated extended Wayland API for resetting only
  // the composition.
  surrounding_text_tracker_.CancelComposition();
  if (text_input_v3_) {
    text_input_v3_->Reset();
  } else if (text_input_v1_) {
    text_input_v1_->Reset();
  }
}

void WaylandInputMethodContext::WillUpdateFocus(TextInputClient* old_client,
                                                TextInputClient* new_client) {
  if (old_client) {
    past_clients_.try_emplace(old_client, old_client->AsWeakPtr());
  }
}

void WaylandInputMethodContext::UpdateFocus(
    bool has_client,
    TextInputType old_type,
    const TextInputClientAttributes& new_client_attributes,
    TextInputClient::FocusReason reason) {
  attributes_ = new_client_attributes;

  // Cached surrounding text and cursor rect belong to the previously focused
  // text input client, so they must not be sent when re-enabling.
  if (text_input_v3_) {
    text_input_v3_->ClearCachedState();
  }

  // This prevents unnecessarily hiding/showing the virtual keyboard.
  TextInputType new_type = new_client_attributes.input_type;
  bool skip_vk_update =
      old_type != TEXT_INPUT_TYPE_NONE && new_type != TEXT_INPUT_TYPE_NONE;

  if (old_type != TEXT_INPUT_TYPE_NONE)
    Blur(skip_vk_update);
  if (new_type != TEXT_INPUT_TYPE_NONE)
    Focus(skip_vk_update);
}

void WaylandInputMethodContext::Focus(bool skip_virtual_keyboard_update) {
  focused_ = true;
  MaybeUpdateActivated(skip_virtual_keyboard_update);
}

void WaylandInputMethodContext::Blur(bool skip_virtual_keyboard_update) {
  focused_ = false;
  pending_display_virtual_keyboard_ = false;
  MaybeUpdateActivated(skip_virtual_keyboard_update);
}

void WaylandInputMethodContext::SetCursorLocation(const gfx::Rect& rect) {
  if (!text_input_v3_ && !text_input_v1_) {
    return;
  }
  WaylandWindow* focused_window =
      text_input_v3_
          ? connection_->window_manager()->GetCurrentTextInputFocusedWindow()
          : connection_->window_manager()->GetCurrentKeyboardFocusedWindow();
  if (!focused_window && text_input_v3_ && focused_ && window_) {
    // The text input client may be focused before the compositor sends
    // zwp_text_input_v3.enter (e.g. when the window regains focus). The cursor
    // rect is still needed so that it can be sent along with the enable
    // request, which resets all state on the compositor side. Compute it
    // relative to the root window of this context, which is the surface that
    // will receive text input focus.
    focused_window = window_->GetRootParentWindow();
  }
  if (!focused_window) {
    return;
  }
  // The protocol expects surface-local coordinates, which are window-local
  // DIP scaled by the window's ui_scale.
  const gfx::Rect rect_in_surface = gfx::ScaleToEnclosingRectIgnoringError(
      rect - focused_window->GetBoundsInDIP().OffsetFromOrigin(),
      focused_window->applied_state().ui_scale);
  if (text_input_v3_) {
    text_input_v3_->SetCursorRect(rect_in_surface);
  } else {
    text_input_v1_->SetCursorRect(rect_in_surface);
  }
}

void WaylandInputMethodContext::SetSurroundingText(
    const std::u16string& text,
    const gfx::Range& text_range,
    const gfx::Range& composition_range,
    const gfx::Range& selection_range) {
  if (IsPasswordInput()) {
    return;
  }
  DVLOG(1) << __func__ << " text=" << text << " text_range=" << text_range
           << " composition_range=" << composition_range
           << " selection_range=" << selection_range;
  if (!selection_range.IsBoundedBy(text_range)) {
    // There seems some edge case that selection_range is outside of text_range.
    // In the case we ignore it temporarily, wishing the next event will
    // update the tracking correctly.
    // See also crbug.com/1457178.
    LOG(ERROR) << "selection_range is not bounded by text_range: "
               << selection_range.ToString() << ", " << text_range.ToString();
    // Make a crash report for further investigation in the future.
    // Temporarily disabling crash dump for release.
    // TODO(crbug.com/40066238): restore this.
    // base::debug::DumpWithoutCrashing();
    return;
  }

  surrounding_text_tracker_.Update(text, text_range.GetMin(), selection_range);
  SendSurroundingText(text, text_range, composition_range, selection_range);
}

void WaylandInputMethodContext::SendPredictedSurroundingText() {
  const auto& [surrounding_text, utf16_offset, selection, composition] =
      surrounding_text_tracker_.predicted_state();
  SendSurroundingText(
      surrounding_text,
      gfx::Range(utf16_offset, utf16_offset + surrounding_text.length()),
      composition.is_empty() ? gfx::Range::InvalidRange() : composition,
      selection);
}

void WaylandInputMethodContext::SendSurroundingText(
    const std::u16string& text,
    const gfx::Range& text_range,
    const gfx::Range& composition_range,
    const gfx::Range& selection_range) {
  if (IsPasswordInput() || (!text_input_v3_ && !text_input_v1_)) {
    return;
  }

  // Convert into UTF8 unit.
  size_t utf16_offset = text_range.GetMin();
  std::vector<size_t> offsets_for_adjustment = {
      selection_range.start() - utf16_offset,
      selection_range.end() - utf16_offset};
  std::string text_utf8 =
      base::UTF16ToUTF8AndAdjustOffsets(text, &offsets_for_adjustment);
  if (offsets_for_adjustment[0] == std::u16string::npos ||
      offsets_for_adjustment[1] == std::u16string::npos) {
    LOG(DFATAL) << "The selection range is invalid.";
    return;
  }
  gfx::Range selection_range_utf8 = {
      static_cast<uint32_t>(offsets_for_adjustment[0]),
      static_cast<uint32_t>(offsets_for_adjustment[1])};

  // To ensure trimming around cursor position, selection is used and not
  // preedit.
  auto trimmed =
      TrimSurroundingTextForStandard(text_utf8, selection_range_utf8);
  if (!trimmed.has_value()) {
    surrounding_text_tracker_.Reset();
    return;
  }

  text_utf8 = std::move(trimmed->text);
  surrounding_text_offset_ = trimmed->offset;

  gfx::Range relocated_preedit_range;
  if (composition_range.IsValid()) {
    if (!composition_range.IsBoundedBy(text_range)) {
      // This is caused by incorrect value passed from the caller.
      // As this likely indicates something went wrong in the input method stack
      // ignore this request.
      LOG(ERROR) << "composition_range is not bounded by text_range: "
                 << composition_range.ToString() << ", "
                 << text_range.ToString();
      return;
    }
    std::vector<size_t> preedit_range = {
        composition_range.start() - utf16_offset,
        composition_range.end() - utf16_offset};
    base::UTF16ToUTF8AndAdjustOffsets(text, &preedit_range);
    if (preedit_range[0] < surrounding_text_offset_ ||
        preedit_range[1] < surrounding_text_offset_ ||
        preedit_range[0] > (surrounding_text_offset_ + text_utf8.size()) ||
        preedit_range[1] > (surrounding_text_offset_ + text_utf8.size())) {
      // The preedit range is outside of the surrounding text range.
      // This can happen when the surrounding text is trimmed.
      // In this case, the preedit range is invalid.
      relocated_preedit_range = gfx::Range::InvalidRange();
    } else {
      relocated_preedit_range = {preedit_range[0] - surrounding_text_offset_,
                                 preedit_range[1] - surrounding_text_offset_};
    }
  } else {
    relocated_preedit_range = gfx::Range::InvalidRange();
  }

  gfx::Range relocated_selection_range(
      selection_range_utf8.start() - surrounding_text_offset_,
      selection_range_utf8.end() - surrounding_text_offset_);
  if (text_input_v3_) {
    text_input_v3_->SetSurroundingText(text_utf8, relocated_preedit_range,
                                       relocated_selection_range);
  } else {
    text_input_v1_->SetSurroundingText(text_utf8, relocated_preedit_range,
                                       relocated_selection_range);
  }
}

bool WaylandInputMethodContext::IsPasswordInput() const {
  return attributes_.input_type == TEXT_INPUT_TYPE_PASSWORD ||
         (attributes_.flags & (TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD |
                               TEXT_INPUT_FLAG_HAS_BEEN_CUSTOM_PASSWORD));
}

VirtualKeyboardController*
WaylandInputMethodContext::GetVirtualKeyboardController() {
  if (!text_input_v3_ && !text_input_v1_) {
    return nullptr;
  }
  return this;
}

bool WaylandInputMethodContext::SynthesizeKeylessCommitPress(
    std::optional<char16_t> ch,
    KeyEvent* event) const {
  if (!text_input_v3_) {
    return false;
  }
  const DomKey key = ch ? DomKey::FromCharacter(*ch) : DomKey::PROCESS;
  DomCode code = DomCode::NONE;
  KeyboardCode key_code = ch ? VKEY_UNKNOWN : VKEY_PROCESSKEY;
  int flags = EF_NONE;
  auto* engine = KeyboardLayoutEngineManager::GetKeyboardLayoutEngine();
  DomKey candidate_key;
  KeyboardCode candidate_vkey;
  if (ch && engine &&
      engine->Lookup(DomCode::SPACE, EF_NONE, &candidate_key,
                     &candidate_vkey) &&
      candidate_key != DomKey::UNIDENTIFIED) {
    for (int mods : {EF_NONE, EF_SHIFT_DOWN, EF_ALTGR_DOWN,
                     EF_SHIFT_DOWN | EF_ALTGR_DOWN}) {
      for (size_t i = 0; i <= kWritingSystemKeyDomCodes.size(); ++i) {
        DomCode c = i == 0 ? DomCode::SPACE : kWritingSystemKeyDomCodes[i - 1];
        if (engine->Lookup(c, mods, &candidate_key, &candidate_vkey) &&
            candidate_key == key) {
          *event = KeyEvent(EventType::kKeyPressed, candidate_vkey, c, mods,
                            key, EventTimeForNow());
          return true;
        }
      }
    }
  } else if (ch) {
    code = UsLayoutDomKeyToDomCode(key);
    key_code = DomCodeToUsLayoutKeyboardCode(code);
    if (code != DomCode::NONE &&
        DomCodeToUsLayoutCharacter(code, EF_NONE) != *ch) {
      flags = EF_SHIFT_DOWN;
    }
  }
  *event = KeyEvent(EventType::kKeyPressed, key_code, code, flags, key,
                    EventTimeForNow());
  return true;
}

bool WaylandInputMethodContext::DisplayVirtualKeyboard() {
  if (!text_input_v3_ && !text_input_v1_) {
    return false;
  }

  if (text_input_v1_) {
    text_input_v1_->ShowInputPanel();
  } else if (activated_) {
    text_input_v3_->ShowInputPanel();
  } else if (focused_) {
    // Show the input panel once zwp_text_input_v3.enter arrives.
    pending_display_virtual_keyboard_ = true;
  } else {
    return false;
  }
  return true;
}

void WaylandInputMethodContext::DismissVirtualKeyboard() {
  if (!text_input_v3_ && !text_input_v1_) {
    return;
  }

  pending_display_virtual_keyboard_ = false;
  // text-input-v3 version 1 has no request to hide the input panel; it is
  // hidden when text input is disabled.
  if (text_input_v1_) {
    text_input_v1_->HideInputPanel();
  }
}

void WaylandInputMethodContext::AddObserver(
    VirtualKeyboardControllerObserver* observer) {
  NOTIMPLEMENTED_LOG_ONCE();
}

void WaylandInputMethodContext::RemoveObserver(
    VirtualKeyboardControllerObserver* observer) {
  NOTIMPLEMENTED_LOG_ONCE();
}

bool WaylandInputMethodContext::IsKeyboardVisible() {
  return virtual_keyboard_visible_;
}

void WaylandInputMethodContext::OnPreeditString(
    std::string_view text,
    const std::vector<SpanStyle>& spans,
    const gfx::Range& preedit_cursor) {
  CompositionText composition_text;
  composition_text.text = base::UTF8ToUTF16(text);
  bool has_composition_style = false;
  for (const auto& span : spans) {
    auto start_offset = OffsetFromUTF8Offset(text, span.index);
    if (!start_offset)
      continue;
    auto end_offset = OffsetFromUTF8Offset(text, span.index + span.length);
    if (!end_offset)
      continue;
    const auto& style = span.style;
    if (!style.has_value())
      continue;
    if (style->type == ImeTextSpan::Type::kComposition) {
      has_composition_style = true;
    }
    composition_text.ime_text_spans.emplace_back(style->type, *start_offset,
                                                 *end_offset, style->thickness);
  }
  if (!preedit_cursor.IsValid()) {
    // This is the case if a preceding preedit_cursor event in text-input-v1 was
    // not received or an explicit negative value was requested to hide the
    // cursor.
    // TODO (crbug.com/40263583) Evaluate if InvalidRange should be set here and
    // make surrounding text tracker handle that. Currently surrounding text
    // tracker does not support invalid ranges and would result in a crash if
    // so. So set the cursor at the end of composition text as a fallback.
    composition_text.selection = gfx::Range(composition_text.text.length());
  } else {
    std::vector<size_t> offsets = {
        static_cast<uint32_t>(preedit_cursor.start()),
        static_cast<uint32_t>(preedit_cursor.end())};
    base::UTF8ToUTF16AndAdjustOffsets(text, &offsets);
    if (desktop_environment_ == base::nix::DESKTOP_ENVIRONMENT_GNOME) {
      if (!compositor_sends_invalid_cursor_end_) {
        // This was seen in gnome where it sends erroneous value for cursor_end
        // in text-input-v3 [1].
        // Currently only way to detect this is by checking if cursor end is
        // less than cursor start or the value is invalid.
        //
        // [1] https://gitlab.gnome.org/GNOME/mutter/-/issues/3547
        if (offsets[1] == std::u16string::npos || offsets[1] < offsets[0]) {
          DVLOG(1) << "Detected invalid cursor end in gnome. Will disable "
                      "preedit selection";
          compositor_sends_invalid_cursor_end_ = true;
        }
      }
      // Once an erroneous cursor end value is detected, it always be wrong
      // going forward.
      // So set it equal to cursor begin as workaround, i.e. default to cursor
      // position at cursor_begin instead of using a selection.
      if (compositor_sends_invalid_cursor_end_) {
        offsets[1] = offsets[0];
      }
    }
    if (offsets[0] == std::u16string::npos ||
        offsets[1] == std::u16string::npos) {
      DVLOG(1) << "got invalid cursor position (byte offset)="
               << preedit_cursor.start() << "-" << preedit_cursor.end();
      // Invalid cursor position. Do nothing.
      return;
    }
    composition_text.selection = gfx::Range(offsets[0], offsets[1]);
  }

  if (!composition_text.text.empty() && !has_composition_style) {
    // If no explicit composition style is specified, add default composition
    // style to the composition text. text-input-v3 has no styling, but its
    // cursor range marks the text to highlight, e.g. the segment being
    // converted by a Japanese IME, so emphasize that part.
    const size_t length = composition_text.text.length();
    const gfx::Range& selection = composition_text.selection;
    const size_t active_start = selection.is_empty() ? 0 : selection.GetMin();
    const size_t active_end = selection.is_empty() ? 0 : selection.GetMax();
    auto add_span = [&](size_t start, size_t end,
                        ImeTextSpan::Thickness thickness) {
      if (start < end) {
        composition_text.ime_text_spans.emplace_back(
            ImeTextSpan::Type::kComposition, start, end, thickness);
      }
    };
    add_span(0, active_start, ImeTextSpan::Thickness::kThin);
    add_span(active_start, active_end, ImeTextSpan::Thickness::kThick);
    add_span(active_end, length, ImeTextSpan::Thickness::kThin);
  }

  surrounding_text_tracker_.OnSetCompositionText(composition_text);
  ime_delegate_->OnPreeditChanged(composition_text);
}

void WaylandInputMethodContext::OnCommitString(std::string_view text) {
  if (pending_keep_selection_) {
    surrounding_text_tracker_.OnConfirmCompositionText(true);
    ime_delegate_->OnConfirmCompositionText(true);
    pending_keep_selection_ = false;
    return;
  }
  std::u16string text_utf16 = base::UTF8ToUTF16(text);
  surrounding_text_tracker_.OnInsertText(
      text_utf16,
      TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  ime_delegate_->OnCommit(text_utf16);
}

void WaylandInputMethodContext::OnCursorPosition(int32_t index,
                                                 int32_t anchor) {
  const auto& [surrounding_text, utf16_offset, selection,
               unused_composition_text] =
      surrounding_text_tracker_.predicted_state();

  if (surrounding_text.empty()) {
    LOG(ERROR) << "SetSurroundingText should run before OnCursorPosition.";
    return;
  }

  // Adjust index and anchor to the position in `surrounding_text_`.
  // `index` and `anchor` sent from Exo is for the surrounding text sent to Exo
  // which could be trimmed when the actual surrounding text is longer than 4000
  // bytes.
  // Note that `index` and `anchor` is guaranteed to be under 4000 bytes,
  // adjusted index and anchor below won't overflow.
  std::vector<size_t> offsets = {index + surrounding_text_offset_,
                                 anchor + surrounding_text_offset_};
  base::UTF8ToUTF16AndAdjustOffsets(base::UTF16ToUTF8(surrounding_text),
                                    &offsets);
  if (offsets[0] == std::u16string::npos ||
      offsets[0] > surrounding_text.size()) {
    LOG(ERROR) << "Invalid index is specified.";
    return;
  }
  if (offsets[1] == std::u16string::npos ||
      offsets[1] > surrounding_text.size()) {
    LOG(ERROR) << "Invalid anchor is specified.";
    return;
  }

  const gfx::Range new_selection_range =
      gfx::Range(offsets[1] + utf16_offset, offsets[0] + utf16_offset);

  surrounding_text_tracker_.OnSetEditableSelectionRange(new_selection_range);
}

void WaylandInputMethodContext::OnDeleteSurroundingTextAroundCursor(
    uint32_t before_length,
    uint32_t after_length) {
  const auto& [surrounding_text, utf16_offset, selection, composition] =
      surrounding_text_tracker_.predicted_state();
  CHECK(selection.IsValid(), base::NotFatalUntil::M163);

  // The preedit text is removed before the deletion, so delete around it if
  // present. The lengths exclude the selection.
  const gfx::Range& range = composition.is_empty() ? selection : composition;
  std::vector<size_t> offsets = {range.GetMin() - utf16_offset,
                                 range.GetMax() - utf16_offset};
  const std::string text_utf8 =
      base::UTF16ToUTF8AndAdjustOffsets(surrounding_text, &offsets);
  if (std::ranges::contains(offsets, std::u16string::npos)) {
    LOG(ERROR) << "The selection range for surrounding text is invalid.";
    return;
  }

  // Clamp the deletion to the surrounding text.
  DeleteSurroundingTextInRange(
      offsets[0] - std::min<size_t>(before_length, offsets[0]),
      std::min<size_t>(offsets[1] + after_length, text_utf8.size()));
}

void WaylandInputMethodContext::OnDeleteSurroundingTextRelativeToCursor(
    int32_t index,
    uint32_t length) {
  const auto& [surrounding_text, utf16_offset, selection, unused_composition] =
      surrounding_text_tracker_.predicted_state();
  CHECK(selection.IsValid(), base::NotFatalUntil::M163);

  // Convert the cursor, which is the end of the selection, to UTF-8 bytes.
  std::vector<size_t> cursor = {selection.end() - utf16_offset};
  const std::string text_utf8 =
      base::UTF16ToUTF8AndAdjustOffsets(surrounding_text, &cursor);
  if (cursor[0] == std::u16string::npos) {
    LOG(ERROR) << "The cursor position is invalid.";
    return;
  }

  const int64_t start = static_cast<int64_t>(cursor[0]) + index;
  const int64_t end = start + length;
  if (start < 0 || end > static_cast<int64_t>(text_utf8.size())) {
    LOG(ERROR) << "The deletion range is outside of the surrounding text.";
    return;
  }
  DeleteSurroundingTextInRange(static_cast<size_t>(start),
                               static_cast<size_t>(end));
}

void WaylandInputMethodContext::DeleteSurroundingTextInRange(size_t start,
                                                             size_t end) {
  const auto& [surrounding_text, utf16_offset, selection, unused_composition] =
      surrounding_text_tracker_.predicted_state();
  CHECK(selection.IsValid(), base::NotFatalUntil::M163);

  std::vector<size_t> offsets_for_adjustment = {start, end};
  base::UTF8ToUTF16AndAdjustOffsets(base::UTF16ToUTF8(surrounding_text),
                                    &offsets_for_adjustment);
  if (std::ranges::contains(offsets_for_adjustment, std::u16string::npos)) {
    LOG(ERROR) << "The selection range for surrounding text is invalid.";
    return;
  }

  if (selection.GetMin() < offsets_for_adjustment[0] + utf16_offset ||
      selection.GetMax() > offsets_for_adjustment[1] + utf16_offset) {
    // The range is started after the selection, or ended before the selection,
    // which is not supported.
    LOG(ERROR) << "The deletion range needs to cover whole selection range.";
    return;
  }

  size_t before = selection.GetMin() - offsets_for_adjustment[0] - utf16_offset;
  size_t after = offsets_for_adjustment[1] + utf16_offset - selection.GetMax();

  surrounding_text_tracker_.OnExtendSelectionAndDelete(before, after);
  ime_delegate_->OnDeleteSurroundingText(before, after);
}

void WaylandInputMethodContext::OnKeysym(uint32_t keysym,
                                         uint32_t state,
                                         uint32_t modifiers_bits,
                                         uint32_t time) {
#if BUILDFLAG(USE_XKBCOMMON)
  auto* layout_engine = KeyboardLayoutEngineManager::GetKeyboardLayoutEngine();
  if (!layout_engine)
    return;

  std::optional<std::vector<std::string_view>> modifiers;
  std::vector<std::string_view> modifier_content;
  for (size_t i = 0; i < modifiers_map_.size(); ++i) {
    if (modifiers_bits & (1 << i)) {
      modifier_content.emplace_back(modifiers_map_[i]);
    }
  }
  modifiers = std::move(modifier_content);

  DomCode dom_code = static_cast<XkbKeyboardLayoutEngine*>(layout_engine)
                         ->GetDomCodeByKeysym(keysym, modifiers);
  if (dom_code == DomCode::NONE) {
    return;
  }

  // Keyboard might not exist.
  int device_id = connection_->seat()->keyboard()
                      ? connection_->seat()->keyboard()->device_id()
                      : 0;

  EventType type = state == WL_KEYBOARD_KEY_STATE_PRESSED
                       ? EventType::kKeyPressed
                       : EventType::kKeyReleased;
  key_delegate_->OnKeyboardKeyEvent(
      type, dom_code, /*xkb_keycode=*/std::nullopt, /*repeat=*/false,
      std::nullopt, wl::EventMillisecondsToTimeTicks(time), device_id,
      WaylandKeyboard::KeyEventKind::kKey);
#else
  NOTIMPLEMENTED();
#endif
}

void WaylandInputMethodContext::OnInputPanelState(uint32_t state) {
  virtual_keyboard_visible_ = (state & 1) != 0;
  // Note: Currently there's no support of VirtualKeyboardControllerObserver.
  // In the future, we may need to support it. Specifically,
  // RenderWidgetHostViewAura would like to know the VirtualKeyboard's
  // region somehow.
}

void WaylandInputMethodContext::OnModifiersMap(
    std::vector<std::string> modifiers_map) {
  modifiers_map_ = std::move(modifiers_map);
}

void WaylandInputMethodContext::OnTextInputFocusChanged(bool focused) {
  CHECK(text_input_v3_);
  MaybeUpdateActivated(false);
}

void WaylandInputMethodContext::OnKeyboardFocusChanged(bool focused) {
  if (text_input_v3_) {
    // For text-input-v3, zwp_text_input_l3::{enter,leave} is used instead.
    return;
  }
  window_focused_ = focused;
  MaybeUpdateActivated(false);
}

bool WaylandInputMethodContext::WindowHasTextInputFocusForTextInputV3() const {
  if (!text_input_v3_ || !window_) {
    return false;
  }
  // Bubbles are wl_subsurfaces, so zwp_text_input_v3.enter is received for the
  // surface of their closest xdg_toplevel or xdg_popup ancestor instead.
  WaylandWindow* target = window_->AsWaylandBubble()
                              ? window_->GetXdgParentWindow()
                              : window_.get();
  auto* focused_window =
      connection_->window_manager()->GetCurrentTextInputFocusedWindow();
  return focused_window && focused_window == target;
}

bool WaylandInputMethodContext::WindowIsActiveForTextInputV1() const {
  if (!text_input_v1_ || !window_) {
    return false;
  }
  return
      // The associated window has keyboard focus
      window_focused_ ||
      // If no keyboard is connected, the toplevel window active state is used
      // to deduce if this window is active.
      (!connection_->seat()->keyboard() &&
       window_->GetRootParentWindow()->IsActive());
}

void WaylandInputMethodContext::MaybeUpdateActivated(
    bool skip_virtual_keyboard_update) {
  if (!text_input_v3_ && !text_input_v1_) {
    return;
  }

  // Activate Wayland IME only if the following conditions are met:
  // 1) InputMethod has some TextInputClient connected.
  // 2) The associated window for this context (or, for text-input-v3 in a
  //    bubble, its xdg parent window) is focused, or there is an active window
  //    for text-input-v1.
  bool activated = focused_ && (WindowHasTextInputFocusForTextInputV3() ||
                                WindowIsActiveForTextInputV1());
  if (activated_ == activated)
    return;

  activated_ = activated;
  if (activated) {
    if (text_input_v3_) {
      text_input_v3_->SetClient(text_input_v3_client_.get());
      text_input_v3_->Enable(attributes_.input_type, attributes_.flags,
                             attributes_.should_do_learning);
      // For text-input-v3, the input panel is shown only on explicit requests
      // (e.g. a click or tap in the text field), as enabling again would show
      // it on every focus change.
      if (std::exchange(pending_display_virtual_keyboard_, false)) {
        text_input_v3_->ShowInputPanel();
      }
    } else {
      text_input_v1_->SetClient(text_input_v1_client_.get());
      text_input_v1_->Activate(window_.get());
      text_input_v1_->SetContentType(attributes_.input_type, attributes_.flags,
                                     attributes_.should_do_learning);
      if (!skip_virtual_keyboard_update) {
        DisplayVirtualKeyboard();
      }
    }
  } else {
    if (text_input_v3_) {
      text_input_v3_->Disable();
    } else {
      if (!skip_virtual_keyboard_update) {
        DismissVirtualKeyboard();
      }
      text_input_v1_->Deactivate();
    }
  }
}

}  // namespace ui
