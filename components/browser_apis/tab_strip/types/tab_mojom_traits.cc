// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_apis/tab_strip/types/tab_mojom_traits.h"

#include <cstdint>
#include <optional>
#include <utility>

#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"

tabs_api::mojom::FaviconKind
mojo::EnumTraits<tabs_api::mojom::FaviconKind, tabs_api::FaviconKind>::ToMojom(
    tabs_api::FaviconKind input) {
  switch (input) {
    case tabs_api::FaviconKind::kUnknown:
      return tabs_api::mojom::FaviconKind::kUnknown;
    case tabs_api::FaviconKind::kHidden:
      return tabs_api::mojom::FaviconKind::kHidden;
    case tabs_api::FaviconKind::kDefault:
      return tabs_api::mojom::FaviconKind::kDefault;
    case tabs_api::FaviconKind::kCustom:
      return tabs_api::mojom::FaviconKind::kCustom;
  }
  NOTREACHED();
}

std::optional<tabs_api::FaviconKind> mojo::EnumTraits<
    tabs_api::mojom::FaviconKind,
    tabs_api::FaviconKind>::FromMojom(tabs_api::mojom::FaviconKind input) {
  switch (input) {
    case tabs_api::mojom::FaviconKind::kUnknown:
      return tabs_api::FaviconKind::kUnknown;
    case tabs_api::mojom::FaviconKind::kHidden:
      return tabs_api::FaviconKind::kHidden;
    case tabs_api::mojom::FaviconKind::kDefault:
      return tabs_api::FaviconKind::kDefault;
    case tabs_api::mojom::FaviconKind::kCustom:
      return tabs_api::FaviconKind::kCustom;
  }
  return std::nullopt;
}

tabs_api::mojom::TabUnderlinePhase mojo::EnumTraits<
    tabs_api::mojom::TabUnderlinePhase,
    tabs_api::TabUnderlinePhase>::ToMojom(tabs_api::TabUnderlinePhase input) {
  switch (input) {
    case tabs_api::TabUnderlinePhase::kUnknown:
      return tabs_api::mojom::TabUnderlinePhase::kUnknown;
    case tabs_api::TabUnderlinePhase::kHidden:
      return tabs_api::mojom::TabUnderlinePhase::kHidden;
    case tabs_api::TabUnderlinePhase::kShowing:
      return tabs_api::mojom::TabUnderlinePhase::kShowing;
    case tabs_api::TabUnderlinePhase::kRampingDown:
      return tabs_api::mojom::TabUnderlinePhase::kRampingDown;
  }
  NOTREACHED();
}

std::optional<tabs_api::TabUnderlinePhase> mojo::EnumTraits<
    tabs_api::mojom::TabUnderlinePhase,
    tabs_api::TabUnderlinePhase>::FromMojom(tabs_api::mojom::TabUnderlinePhase
                                                input) {
  switch (input) {
    case tabs_api::mojom::TabUnderlinePhase::kUnknown:
      return tabs_api::TabUnderlinePhase::kUnknown;
    case tabs_api::mojom::TabUnderlinePhase::kHidden:
      return tabs_api::TabUnderlinePhase::kHidden;
    case tabs_api::mojom::TabUnderlinePhase::kShowing:
      return tabs_api::TabUnderlinePhase::kShowing;
    case tabs_api::mojom::TabUnderlinePhase::kRampingDown:
      return tabs_api::TabUnderlinePhase::kRampingDown;
  }
  return std::nullopt;
}

tabs_api::TabUnderlinePhase mojo::StructTraits<
    tabs_api::mojom::TabUnderlineStateDataView,
    tabs_api::TabUnderlineState>::phase(const tabs_api::TabUnderlineState&
                                            native) {
  return native.phase;
}

uint32_t mojo::StructTraits<tabs_api::mojom::TabUnderlineStateDataView,
                            tabs_api::TabUnderlineState>::
    cycle_seq(const tabs_api::TabUnderlineState& native) {
  return native.cycle_seq;
}

bool mojo::StructTraits<tabs_api::mojom::TabUnderlineStateDataView,
                        tabs_api::TabUnderlineState>::
    Read(tabs_api::mojom::TabUnderlineStateDataView view,
         tabs_api::TabUnderlineState* out) {
  if (!view.ReadPhase(&out->phase)) {
    return false;
  }
  out->cycle_seq = view.cycle_seq();
  return true;
}

const tabs_api::NodeId& mojo::StructTraits<MojoTabView, NativeTab>::id(
    const NativeTab& native) {
  return native.id;
}

std::string mojo::StructTraits<MojoTabView, NativeTab>::title(
    const NativeTab& native) {
  return base::UTF16ToUTF8(native.title);
}

const GURL& mojo::StructTraits<MojoTabView, NativeTab>::url(
    const NativeTab& native) {
  return native.url;
}

const gfx::ImageSkia& mojo::StructTraits<MojoTabView, NativeTab>::favicon(
    const NativeTab& native) {
  return native.favicon;
}

const std::optional<gfx::ImageSkia>&
mojo::StructTraits<MojoTabView, NativeTab>::crashed_favicon(
    const NativeTab& native) {
  return native.crashed_favicon;
}

const std::vector<tabs::TabAlert>&
mojo::StructTraits<MojoTabView, NativeTab>::alert_states(
    const NativeTab& native) {
  return native.alert_states;
}

tabs::TabNetworkState mojo::StructTraits<MojoTabView, NativeTab>::network_state(
    const NativeTab& native) {
  return native.network_state;
}

bool mojo::StructTraits<MojoTabView, NativeTab>::is_active(
    const NativeTab& native) {
  return native.is_active;
}

bool mojo::StructTraits<MojoTabView, NativeTab>::is_selected(
    const NativeTab& native) {
  return native.is_selected;
}

bool mojo::StructTraits<MojoTabView, NativeTab>::is_detachable(
    const NativeTab& native) {
  return native.is_detachable;
}

bool mojo::StructTraits<MojoTabView, NativeTab>::can_close(
    const NativeTab& native) {
  return native.can_close;
}

bool mojo::StructTraits<MojoTabView, NativeTab>::is_blocked(
    const NativeTab& native) {
  return native.is_blocked;
}

bool mojo::StructTraits<MojoTabView, NativeTab>::is_crashed(
    const NativeTab& native) {
  return native.is_crashed;
}

bool mojo::StructTraits<MojoTabView, NativeTab>::needs_attention(
    const NativeTab& native) {
  return native.needs_attention;
}

tabs_api::FaviconKind mojo::StructTraits<MojoTabView, NativeTab>::favicon_kind(
    const NativeTab& native) {
  return native.favicon_kind;
}

bool mojo::StructTraits<MojoTabView, NativeTab>::should_hide_throbber(
    const NativeTab& native) {
  return native.should_hide_throbber;
}

bool mojo::StructTraits<MojoTabView, NativeTab>::should_render_loading_title(
    const NativeTab& native) {
  return native.should_render_loading_title;
}

bool mojo::StructTraits<MojoTabView, NativeTab>::should_show_discard_status(
    const NativeTab& native) {
  return native.should_show_discard_status;
}

const tabs_api::TabUnderlineState&
mojo::StructTraits<MojoTabView, NativeTab>::glic_underline(
    const NativeTab& native) {
  return native.glic_underline;
}

std::string mojo::StructTraits<MojoTabView, NativeTab>::accessible_name(
    const NativeTab& native) {
  return base::UTF16ToUTF8(native.accessible_name);
}

base::TimeTicks mojo::StructTraits<MojoTabView, NativeTab>::last_active(
    const NativeTab& native) {
  return native.last_active;
}

bool mojo::StructTraits<MojoTabView, NativeTab>::Read(MojoTabView view,
                                                      NativeTab* out) {
  std::string utf8_title;
  std::string utf8_accessible_name;
  if (!view.ReadId(&out->id) || !view.ReadTitle(&utf8_title) ||
      !view.ReadUrl(&out->url) || !view.ReadFavicon(&out->favicon) ||
      !view.ReadCrashedFavicon(&out->crashed_favicon) ||
      !view.ReadAlertStates(&out->alert_states) ||
      !view.ReadNetworkState(&out->network_state) ||
      !view.ReadFaviconKind(&out->favicon_kind) ||
      !view.ReadGlicUnderline(&out->glic_underline) ||
      !view.ReadAccessibleName(&utf8_accessible_name) ||
      !view.ReadLastActive(&out->last_active)) {
    return false;
  }

  out->title = base::UTF8ToUTF16(utf8_title);
  out->is_active = view.is_active();
  out->is_selected = view.is_selected();
  out->is_detachable = view.is_detachable();
  out->can_close = view.can_close();
  out->is_blocked = view.is_blocked();
  out->is_crashed = view.is_crashed();
  out->needs_attention = view.needs_attention();
  out->should_hide_throbber = view.should_hide_throbber();
  out->should_render_loading_title = view.should_render_loading_title();
  out->should_show_discard_status = view.should_show_discard_status();
  out->accessible_name = base::UTF8ToUTF16(utf8_accessible_name);
  return true;
}
