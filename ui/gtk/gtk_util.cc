// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gtk/gtk_util.h"

#include <glib.h>
#include <locale.h>
#include <stddef.h>

#include <cmath>
#include <memory>
#include <string_view>

#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/environment.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_tokenizer.h"
#include "base/strings/string_util.h"
#include "base/synchronization/lock.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/gtk/gtk_compat.h"
#include "ui/gtk/gtk_types.h"
#include "ui/gtk/gtk_ui.h"
#include "ui/gtk/gtk_ui_platform.h"
#include "ui/gtk/nav_button_provider_gtk.h"
#include "ui/linux/linux_ui.h"
#include "ui/ozone/public/ozone_platform.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host_linux.h"

namespace gtk {

namespace {

// Colors read from the GTK theme, keyed by the CSS selector they were queried
// with. Each query builds a chain of style contexts and renders into a small
// bitmap, which costs 50-100 microseconds, and the same selectors are queried
// for every GTK ColorProvider that is built and again on each theme load. The
// results only change with the theme, so they are cached until
// ClearStyleColorCache().
struct StyleColorCache {
  base::flat_map<std::string, SkColor> bg;
  base::flat_map<std::string, SkColor> fg;
  base::flat_map<std::string, SkColor> border;
  base::flat_map<std::string, SkColor> separator;
};

StyleColorCache& GetStyleColorCache() {
  static base::NoDestructor<StyleColorCache> cache;
  return *cache;
}

SkColor GetCachedStyleColor(base::flat_map<std::string, SkColor>& cache,
                            const std::string& css_selector,
                            SkColor (*compute)(const std::string&)) {
  auto it = cache.find(css_selector);
  if (it == cache.end()) {
    it = cache.emplace(css_selector, compute(css_selector)).first;
  }
  return it->second;
}

const char kAuraTransientParent[] = "aura-transient-parent";

GskRenderNode* GetRenderNodeChild(GskRenderNode* node) {
  switch (gsk_render_node_get_node_type(node)) {
    case GSK_TRANSFORM_NODE:
      return gsk_transform_node_get_child(node);
    case GSK_OPACITY_NODE:
      return gsk_opacity_node_get_child(node);
    case GSK_COLOR_MATRIX_NODE:
      return gsk_color_matrix_node_get_child(node);
    case GSK_REPEAT_NODE:
      return gsk_repeat_node_get_child(node);
    case GSK_CLIP_NODE:
      return gsk_clip_node_get_child(node);
    case GSK_ROUNDED_CLIP_NODE:
      return gsk_rounded_clip_node_get_child(node);
    case GSK_SHADOW_NODE:
      return gsk_shadow_node_get_child(node);
    case GSK_BLUR_NODE:
      return gsk_blur_node_get_child(node);
    case GSK_DEBUG_NODE:
      return gsk_debug_node_get_child(node);
    case GSK_MASK_NODE:
      return gsk_mask_node_get_mask(node);
    case GSK_SUBSURFACE_NODE:
      return gsk_subsurface_node_get_child(node);
    default:
      return nullptr;
  }
}

std::vector<GskRenderNode*> GetRenderNodeChildren(GskRenderNode* node) {
  std::vector<GskRenderNode*> result;
  size_t n_children = 0;
  GskRenderNode* (*get_child)(UI_GTK_CONST GskRenderNode*, guint) = nullptr;
  switch (gsk_render_node_get_node_type(node)) {
    case GSK_CONTAINER_NODE:
      n_children = gsk_container_node_get_n_children(node);
      get_child = gsk_container_node_get_child;
      break;
    case GSK_GL_SHADER_NODE:
      n_children = gsk_gl_shader_node_get_n_children(node);
      get_child = gsk_gl_shader_node_get_child;
      break;
    default:
      return result;
  }
  result.reserve(n_children);
  for (size_t i = 0; i < n_children; i++) {
    result.push_back(get_child(node, i));
  }
  return result;
}

GtkCssContext AppendCssNodeToStyleContextImpl(
    GtkCssContext context,
    const std::string& name,
    const std::string& object_name,
    const std::vector<std::string>& classes,
    GtkStateFlags state,
    float scale) {
  if (GtkCheckVersion(4)) {
    // GTK_TYPE_BOX is used instead of GTK_TYPE_WIDGET because:
    // 1. Widgets are abstract and cannot be created directly.
    // 2. The widget must be a container type so that it unrefs child widgets
    //    on destruction.
    auto* widget_object = object_name.empty()
                              ? g_object_new(GTK_TYPE_BOX, nullptr)
                              : g_object_new(GTK_TYPE_BOX, "css-name",
                                             object_name.c_str(), nullptr);
    auto widget = TakeGObject(GTK_WIDGET(widget_object));

    if (!name.empty()) {
      gtk_widget_set_name(widget, name.c_str());
    }

    std::vector<const char*> css_classes;
    css_classes.reserve(classes.size() + 1);
    for (const auto& css_class : classes) {
      css_classes.push_back(css_class.c_str());
    }
    css_classes.push_back(nullptr);
    gtk_widget_set_css_classes(widget, css_classes.data());

    gtk_widget_set_state_flags(widget, state, false);

    if (context) {
      gtk_widget_set_parent(widget, context.widget());
    }

    gtk_style_context_set_scale(gtk_widget_get_style_context(widget), scale);

    return GtkCssContext(widget, context ? context.root() : widget);
  } else {
    GtkWidgetPath* path =
        context ? gtk_widget_path_copy(gtk_style_context_get_path(context))
                : gtk_widget_path_new();
    gtk_widget_path_append_type(path, G_TYPE_NONE);

    if (!object_name.empty()) {
      gtk_widget_path_iter_set_object_name(path, -1, object_name.c_str());
    }

    if (!name.empty()) {
      gtk_widget_path_iter_set_name(path, -1, name.c_str());
    }

    for (const auto& css_class : classes) {
      gtk_widget_path_iter_add_class(path, -1, css_class.c_str());
    }

    gtk_widget_path_iter_set_state(path, -1, state);

    GtkCssContext child_context(TakeGObject(gtk_style_context_new()));
    gtk_style_context_set_path(child_context, path);
    gtk_style_context_set_state(child_context, state);
    gtk_style_context_set_scale(child_context, scale);
    gtk_style_context_set_parent(child_context, context);

    gtk_widget_path_unref(path);
    return GtkCssContext(child_context);
  }
}

GtkWidget* CreateDummyWindow() {
  GtkWidget* window = GtkToplevelWindowNew();
  gtk_widget_realize(window);
  return window;
}

double GetOpacityFromRenderNode(GskRenderNode* node) {
  CHECK(GtkCheckVersion(4), base::NotFatalUntil::M163);
  if (!node) {
    return 1;
  }

  if (gsk_render_node_get_node_type(node) == GSK_OPACITY_NODE) {
    return gsk_opacity_node_get_opacity(node);
  }
  return GetOpacityFromRenderNode(GetRenderNodeChild(node));
}

}  // namespace

const char* GtkCssMenu() {
  return GtkCheckVersion(4) ? "popover.background.menu contents" : "menu";
}

const char* GtkCssMenuItem() {
  return GtkCheckVersion(4) ? "modelbutton.flat" : "menuitem";
}

const char* GtkCssMenuScrollbar() {
  return GtkCheckVersion(4) ? "scrollbar range" : "scrollbar trough";
}

bool GtkInitFromCommandLine(int* argc, char** argv) {
  // Callers should have already called setlocale(LC_ALL, "") and
  // setlocale(LC_NUMERIC, "C") by now. Chrome does this in
  // service_manager::Main.
  CHECK_EQ(std::string_view(setlocale(LC_NUMERIC, nullptr)), "C",
           base::NotFatalUntil::M163);
  // This prevents GTK from calling setlocale(LC_ALL, ""), which potentially
  // overwrites the LC_NUMERIC locale to something other than "C".
  gtk_disable_setlocale();
  InstallGtkLogWriter();
  return GtkInitCheck(argc, argv);
}

void SetGtkTransientForAura(GtkWidget* dialog,
                            aura::Window* parent,
                            GtkUiPlatform* platform) {
  if (!parent || !parent->GetHost()) {
    return;
  }

  gtk_widget_realize(dialog);
  gfx::AcceleratedWidget parent_id = parent->GetHost()->GetAcceleratedWidget();
  platform->SetGtkWidgetTransientFor(dialog, parent_id);

  // We also set the |parent| as a property of |dialog|, so that we can unlink
  // the two later.
  g_object_set_data(G_OBJECT(dialog), kAuraTransientParent, parent);
}

aura::Window* GetAuraTransientParent(GtkWidget* dialog) {
  return reinterpret_cast<aura::Window*>(
      g_object_get_data(G_OBJECT(dialog), kAuraTransientParent));
}

void ClearAuraTransientParent(GtkWidget* dialog,
                              aura::Window* parent,
                              GtkUiPlatform* platform) {
  CHECK(dialog);
  g_object_set_data(G_OBJECT(dialog), kAuraTransientParent, nullptr);

  if (!parent || !parent->GetHost()) {
    return;
  }

  gfx::AcceleratedWidget parent_id = parent->GetHost()->GetAcceleratedWidget();
  platform->ClearTransientFor(parent_id);
}

base::OnceClosure DisableHostInputHandling(GtkWidget* dialog,
                                           aura::Window* parent) {
  if (!parent) {
    return {};
  }
  auto* host =
      static_cast<views::DesktopWindowTreeHostLinux*>(parent->GetHost());
  if (!host) {
    return {};
  }

  gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
  // In some circumstances the mouse has been captured and by turning off event
  // listening, it is never released. So we manually ensure there is no current
  // capture.
  host->ReleaseCapture();
  return host->DisableEventListening();
}

void ParseButtonLayout(const std::string& button_string,
                       std::vector<views::FrameButton>* leading_buttons,
                       std::vector<views::FrameButton>* trailing_buttons) {
  leading_buttons->clear();
  trailing_buttons->clear();
  bool left_side = true;
  base::StringTokenizer tokenizer(button_string, ":,");
  tokenizer.set_options(base::StringTokenizer::RETURN_DELIMS);
  while (tokenizer.GetNext()) {
    if (tokenizer.token_is_delim()) {
      if (*tokenizer.token_begin() == ':') {
        left_side = false;
      }
    } else {
      std::string_view token = tokenizer.token_piece();
      if (token == "minimize") {
        (left_side ? leading_buttons : trailing_buttons)
            ->push_back(views::FrameButton::kMinimize);
      } else if (token == "maximize") {
        (left_side ? leading_buttons : trailing_buttons)
            ->push_back(views::FrameButton::kMaximize);
      } else if (token == "close") {
        (left_side ? leading_buttons : trailing_buttons)
            ->push_back(views::FrameButton::kClose);
      }
    }
  }
}

CairoSurface::CairoSurface(SkBitmap& bitmap)
    : surface_(cairo_image_surface_create_for_data(
          static_cast<unsigned char*>(bitmap.getAddr(0, 0)),
          CAIRO_FORMAT_ARGB32,
          bitmap.width(),
          bitmap.height(),
          cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, bitmap.width()))),
      cairo_(cairo_create(surface_)) {}

CairoSurface::CairoSurface(void* pixels, int width, int height)
    : surface_(cairo_image_surface_create_for_data(
          static_cast<unsigned char*>(pixels),
          CAIRO_FORMAT_ARGB32,
          width,
          height,
          cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, width))),
      cairo_(cairo_create(surface_)) {}

CairoSurface::CairoSurface(const gfx::Size& size)
    : surface_(cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                          size.width(),
                                          size.height())),
      cairo_(cairo_create(surface_)) {
  CHECK(cairo_surface_status(surface_) == CAIRO_STATUS_SUCCESS,
        base::NotFatalUntil::M163);
  // Clear the surface.
  cairo_save(cairo_);
  cairo_set_source_rgba(cairo_, 0, 0, 0, 0);
  cairo_set_operator(cairo_, CAIRO_OPERATOR_SOURCE);
  cairo_paint(cairo_);
  cairo_restore(cairo_);
}

CairoSurface::~CairoSurface() {
  // `cairo_destroy` and `cairo_surface_destroy` decrease the reference count on
  // `cairo_` and `surface_` objects respectively. The underlying memory is
  // freed if the reference count goes to zero. We use ExtractAsDangling() here
  // to avoid holding a briefly dangling ptr in case the memory is freed.
  cairo_destroy(cairo_.ExtractAsDangling());
  cairo_surface_destroy(surface_.ExtractAsDangling());
}

SkColor CairoSurface::GetAveragePixelValue(bool frame) {
  cairo_surface_flush(surface_);
  const int width = cairo_image_surface_get_width(surface_);
  const int height = cairo_image_surface_get_height(surface_);
  CHECK_EQ(4 * width, cairo_image_surface_get_stride(surface_));
  // SAFETY: `cairo_image_surface_get_data` returns a pointer to the surface's
  // pixel buffer of `height * stride` bytes. `CHECK_EQ` above verifies that
  // `stride == 4 * width` (`sizeof(SkColor) * width`), so the buffer contains
  // `width * height` contiguous `SkColor` elements.
  base::span<const SkColor> data = UNSAFE_BUFFERS(base::span(
      reinterpret_cast<const SkColor*>(cairo_image_surface_get_data(surface_)),
      base::checked_cast<size_t>(width * height)));
  long a = 0, r = 0, g = 0, b = 0;
  unsigned int max_alpha = 0;
  for (SkColor color : data) {
    max_alpha = std::max(SkColorGetA(color), max_alpha);
    a += SkColorGetA(color);
    r += SkColorGetR(color);
    g += SkColorGetG(color);
    b += SkColorGetB(color);
  }
  if (a == 0) {
    return SK_ColorTRANSPARENT;
  }
  return SkColorSetARGB(frame ? max_alpha : a / (width * height), r * 255 / a,
                        g * 255 / a, b * 255 / a);
}

GtkCssContext::GtkCssContext(GtkWidget* widget, GtkWidget* root)
    : widget_(widget), root_(WrapGObject(root)) {
  CHECK(GtkCheckVersion(4), base::NotFatalUntil::M163);
}

GtkCssContext::GtkCssContext(GtkStyleContext* context)
    : context_(WrapGObject(context)) {
  CHECK(!GtkCheckVersion(4), base::NotFatalUntil::M163);
}

GtkCssContext::GtkCssContext() = default;
GtkCssContext::GtkCssContext(const GtkCssContext&) = default;
GtkCssContext::GtkCssContext(GtkCssContext&&) = default;
GtkCssContext& GtkCssContext::operator=(const GtkCssContext&) = default;
GtkCssContext& GtkCssContext::operator=(GtkCssContext&&) = default;
GtkCssContext::~GtkCssContext() {
  widget_.ExtractAsDangling();
}

GtkCssContext::operator GtkStyleContext*() {
  if (GtkCheckVersion(4)) {
    return widget_ ? gtk_widget_get_style_context(widget_) : nullptr;
  }
  return context_;
}

GtkCssContext GtkCssContext::GetParent() {
  if (GtkCheckVersion(4)) {
    return GtkCssContext(WrapGObject(gtk_widget_get_parent(widget_)),
                         root_ == widget_ ? ScopedGObject<GtkWidget>() : root_);
  }
  return GtkCssContext(WrapGObject(gtk_style_context_get_parent(context_)));
}

GtkWidget* GtkCssContext::widget() {
  CHECK(GtkCheckVersion(4), base::NotFatalUntil::M163);
  return widget_;
}

GtkWidget* GtkCssContext::root() {
  CHECK(GtkCheckVersion(4), base::NotFatalUntil::M163);
  return root_;
}

GtkStateFlags StateToStateFlags(ui::NativeTheme::State state) {
  switch (state) {
    case ui::NativeTheme::kDisabled:
      return GTK_STATE_FLAG_INSENSITIVE;
    case ui::NativeTheme::kHovered:
      return GTK_STATE_FLAG_PRELIGHT;
    case ui::NativeTheme::kNormal:
      return GTK_STATE_FLAG_NORMAL;
    case ui::NativeTheme::kPressed:
      return static_cast<GtkStateFlags>(GTK_STATE_FLAG_PRELIGHT |
                                        GTK_STATE_FLAG_ACTIVE);
    default:
      NOTREACHED();
  }
}

NO_SANITIZE("cfi-icall")
GtkCssContext AppendCssNodeToStyleContext(GtkCssContext context,
                                          const std::string& css_node) {
  enum {
    CSS_NAME,
    CSS_OBJECT_NAME,
    CSS_CLASS,
    CSS_PSEUDOCLASS,
    CSS_NONE,
  } part_type = CSS_OBJECT_NAME;

  static const struct {
    std::string_view name;
    GtkStateFlags state_flag;
  } pseudo_classes[] = {
      {"active", GTK_STATE_FLAG_ACTIVE},
      {"hover", GTK_STATE_FLAG_PRELIGHT},
      {"selected", GTK_STATE_FLAG_SELECTED},
      {"disabled", GTK_STATE_FLAG_INSENSITIVE},
      {"indeterminate", GTK_STATE_FLAG_INCONSISTENT},
      {"focus", GTK_STATE_FLAG_FOCUSED},
      {"focus-within", GTK_STATE_FLAG_FOCUS_WITHIN},
      {"backdrop", GTK_STATE_FLAG_BACKDROP},
      {"link", GTK_STATE_FLAG_LINK},
      {"visited", GTK_STATE_FLAG_VISITED},
      {"checked", GTK_STATE_FLAG_CHECKED},
  };

  std::string name;
  std::string object_name;
  std::vector<std::string> classes;
  GtkStateFlags state = GTK_STATE_FLAG_NORMAL;

  base::StringTokenizer t(css_node, ".:()");
  t.set_options(base::StringTokenizer::RETURN_DELIMS);
  while (t.GetNext()) {
    if (t.token_is_delim()) {
      switch (*t.token_begin()) {
        case '(':
          part_type = CSS_NAME;
          break;
        case ')':
          part_type = CSS_NONE;
          break;
        case '.':
          part_type = CSS_CLASS;
          break;
        case ':':
          part_type = CSS_PSEUDOCLASS;
          break;
        default:
          NOTREACHED();
      }
    } else {
      switch (part_type) {
        case CSS_NAME:
          name = t.token();
          break;
        case CSS_OBJECT_NAME:
          object_name = t.token();
          break;
        case CSS_CLASS:
          classes.push_back(t.token());
          break;
        case CSS_PSEUDOCLASS: {
          GtkStateFlags state_flag = GTK_STATE_FLAG_NORMAL;
          for (const auto& pseudo_class_entry : pseudo_classes) {
            if (pseudo_class_entry.name == t.token_piece()) {
              state_flag = pseudo_class_entry.state_flag;
              break;
            }
          }
          constexpr GtkStateFlags kLargestGtk3State =
              GTK_STATE_FLAG_DROP_ACTIVE;
          if (state_flag <= kLargestGtk3State || GtkCheckVersion(4)) {
            state = static_cast<GtkStateFlags>(state | state_flag);
          }
          break;
        }
        case CSS_NONE:
          NOTREACHED();
      }
    }
  }

  // Always add a "chromium" class so that themes can style chromium
  // widgets specially if they want to.
  classes.push_back("chromium");

  float scale = std::round(GetDeviceScaleFactor());

  return AppendCssNodeToStyleContextImpl(context, name, object_name, classes,
                                         state, scale);
}

GtkCssContext GetStyleContextFromCss(const std::string& css_selector) {
  // Prepend a window node to the selector since all widgets must live
  // in a window, but we don't want to specify that every time.
  auto context = AppendCssNodeToStyleContext({}, "window.background");

  for (const auto& widget_type :
       base::SplitString(css_selector, base::kWhitespaceASCII,
                         base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    context = AppendCssNodeToStyleContext(context, widget_type);
  }
  return context;
}

void ApplyCssProviderToContext(GtkCssContext context, GtkCssProvider* provider);

SkColor GetBgColorFromStyleContext(GtkCssContext context) {
  // Backgrounds are more general than solid colors (eg. gradients),
  // but chromium requires us to boil this down to one color.  We
  // cannot use the background-color here because some themes leave it
  // set to a garbage color because a background-image will cover it
  // anyway.  So we instead render the background into a 24x24 bitmap,
  // removing any borders, and hope that we get a good color.
  static base::NoDestructor<ScopedCssProvider> strip_borders(
      GetCssProvider("* {"
                     "border-radius: 0px;"
                     "border-style: none;"
                     "box-shadow: none;"
                     "}"));
  ApplyCssProviderToContext(context, *strip_borders);
  gfx::Size size(24, 24);
  CairoSurface surface(size);
  RenderBackground(size, surface.cairo(), context);
  return surface.GetAveragePixelValue(false);
}

namespace {

SkColor ComputeFgColor(const std::string& css_selector) {
  auto context = GetStyleContextFromCss(css_selector);
  auto fg = GtkStyleContextGetColor(context);
  if (SkColorGetA(fg) == SK_AlphaOPAQUE) {
    return fg;
  }
  return color_utils::GetResultingPaintColor(
      fg, GetBgColorFromStyleContext(context));
}

}  // namespace

SkColor GetFgColor(const std::string& css_selector) {
  return GetCachedStyleColor(GetStyleColorCache().fg, css_selector,
                             &ComputeFgColor);
}

ScopedCssProvider GetCssProvider(const std::string& css) {
  auto provider = TakeGObject(gtk_css_provider_new());
  GtkCssProviderLoadFromData(provider, css.c_str(), -1);
  return provider;
}

void ApplyCssProviderToContext(GtkCssContext context,
                               GtkCssProvider* provider) {
  while (context) {
    gtk_style_context_add_provider(context, GTK_STYLE_PROVIDER(provider),
                                   G_MAXUINT);
    context = context.GetParent();
  }
}

void ApplyCssToContext(GtkCssContext context, const std::string& css) {
  auto provider = GetCssProvider(css);
  ApplyCssProviderToContext(context, provider);
}

void RenderBackground(const gfx::Size& size,
                      cairo_t* cr,
                      GtkCssContext context) {
  if (!context) {
    return;
  }
  RenderBackground(size, cr, context.GetParent());
  gtk_render_background(context, cr, 0, 0, size.width(), size.height());
}

namespace {

SkColor ComputeBgColor(const std::string& css_selector) {
  return GetBgColorFromStyleContext(GetStyleContextFromCss(css_selector));
}

}  // namespace

SkColor GetBgColor(const std::string& css_selector) {
  return GetCachedStyleColor(GetStyleColorCache().bg, css_selector,
                             &ComputeBgColor);
}

namespace {

SkColor ComputeBorderColor(const std::string& css_selector) {
  // Borders have the same issue as backgrounds, due to the
  // border-image property.
  auto context = GetStyleContextFromCss(css_selector);
  gfx::Size size(24, 24);
  CairoSurface surface(size);
  gtk_render_frame(context, surface.cairo(), 0, 0, size.width(), size.height());
  auto border = surface.GetAveragePixelValue(true);
  if (SkColorGetA(border) == SK_AlphaOPAQUE) {
    return border;
  }
  return color_utils::GetResultingPaintColor(
      border, GetBgColorFromStyleContext(context));
}

}  // namespace

SkColor GetBorderColor(const std::string& css_selector) {
  return GetCachedStyleColor(GetStyleColorCache().border, css_selector,
                             &ComputeBorderColor);
}

bool ContextHasClass(GtkCssContext context, const std::string& style_class) {
  bool has_class = gtk_style_context_has_class(context, style_class.c_str());
  if (!GtkCheckVersion(4)) {
    has_class |= gtk_widget_path_iter_has_class(
        gtk_style_context_get_path(context), -1, style_class.c_str());
  }
  return has_class;
}

namespace {

SkColor ComputeSeparatorColor(const std::string& css_selector) {
  auto context = GetStyleContextFromCss(css_selector);
  bool horizontal = ContextHasClass(context, "horizontal");

  int w = 1, h = 1;
  if (GtkCheckVersion(4)) {
    auto size = GetSeparatorSize(horizontal);
    w = size.width();
    h = size.height();
  } else {
    GtkStyleContextGet(context, "min-width", &w, "min-height", &h, nullptr);
  }
  auto border = GtkStyleContextGetBorder(context);
  auto padding = GtkStyleContextGetPadding(context);
  w += border.left() + padding.left() + padding.right() + border.right();
  h += border.top() + padding.top() + padding.bottom() + border.bottom();

  if (horizontal) {
    w = 24;
    h = std::max(h, 1);
  } else {
    CHECK(ContextHasClass(context, "vertical"), base::NotFatalUntil::M163);
    h = 24;
    w = std::max(w, 1);
  }

  CairoSurface surface(gfx::Size(w, h));
  gtk_render_background(context, surface.cairo(), 0, 0, w, h);
  gtk_render_frame(context, surface.cairo(), 0, 0, w, h);
  return surface.GetAveragePixelValue(false);
}

}  // namespace

SkColor GetSeparatorColor(const std::string& css_selector) {
  return GetCachedStyleColor(GetStyleColorCache().separator, css_selector,
                             &ComputeSeparatorColor);
}

void ClearStyleColorCache() {
  StyleColorCache& cache = GetStyleColorCache();
  cache.bg.clear();
  cache.fg.clear();
  cache.border.clear();
  cache.separator.clear();
}

bool IsGtkThemeDark() {
  return color_utils::IsDark(GetBgColor({}));
}

SkColor GetThemeAccentColor() {
  return GetBgColor("treeview.view treeview.view.cell:selected:focus");
}

std::string GetGtkSettingsStringProperty(GtkSettings* settings,
                                         const gchar* prop_name) {
  GValue layout = G_VALUE_INIT;
  g_value_init(&layout, G_TYPE_STRING);
  g_object_get_property(G_OBJECT(settings), prop_name, &layout);
  CHECK(G_VALUE_HOLDS_STRING(&layout), base::NotFatalUntil::M163);
  std::string prop_value(g_value_get_string(&layout));
  g_value_unset(&layout);
  return prop_value;
}

std::vector<std::string> GetThemeChangedSignals(GtkSettings* settings) {
  std::vector<std::string> signals = {
      "notify::gtk-theme-name", "notify::gtk-application-prefer-dark-theme"};
  // GTK 4.20+ binds these to the media features of the theme's CSS provider,
  // so changing them restyles the theme directly.
  for (const char* property :
       {"gtk-interface-color-scheme", "gtk-interface-contrast"}) {
    if (g_object_class_find_property(G_OBJECT_GET_CLASS(settings), property)) {
      signals.push_back(base::StrCat({"notify::", property}));
    }
  }
  return signals;
}

GtkIconTheme* GetDefaultIconTheme() {
  return GtkCheckVersion(4)
             ? gtk_icon_theme_get_for_display(gdk_display_get_default())
             : gtk_icon_theme_get_default();
}

base::ScopedClosureRunner PrependIconThemeSearchPathForTesting(
    const base::FilePath& path) {
  if (GtkCheckVersion(4)) {
    return base::ScopedClosureRunner();
  }
  GtkIconTheme* theme = GetDefaultIconTheme();
  gchar** search_path = nullptr;
  gint n_elements = 0;
  gtk_icon_theme_get_search_path(theme, &search_path, &n_elements);
  gtk_icon_theme_prepend_search_path(theme, path.value().c_str());
  NavButtonProviderGtk::ClearIconCacheForTesting();  // IN-TEST
  return base::ScopedClosureRunner(base::BindOnce(
      [](GtkIconTheme* theme, gchar** search_path, gint n_elements) {
        gtk_icon_theme_set_search_path(
            theme, const_cast<const gchar**>(search_path), n_elements);
        g_strfreev(search_path);
        NavButtonProviderGtk::ClearIconCacheForTesting();  // IN-TEST
      },
      theme, search_path, n_elements));
}

base::ScopedClosureRunner AddGlobalCssForTesting(const std::string& css) {
  ScopedCssProvider provider = GetCssProvider(css);
  if (GtkCheckVersion(4)) {
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(), GTK_STYLE_PROVIDER(provider.get()),
        GTK_STYLE_PROVIDER_PRIORITY_USER);
    return base::ScopedClosureRunner(base::BindOnce(
        [](ScopedCssProvider provider) {
          gtk_style_context_remove_provider_for_display(
              gdk_display_get_default(), GTK_STYLE_PROVIDER(provider.get()));
        },
        std::move(provider)));
  }
  gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
                                            GTK_STYLE_PROVIDER(provider.get()),
                                            GTK_STYLE_PROVIDER_PRIORITY_USER);
  return base::ScopedClosureRunner(base::BindOnce(
      [](ScopedCssProvider provider) {
        gtk_style_context_remove_provider_for_screen(
            gdk_screen_get_default(), GTK_STYLE_PROVIDER(provider.get()));
      },
      std::move(provider)));
}

void GtkWindowDestroy(GtkWidget* widget) {
  if (GtkCheckVersion(4)) {
    gtk_window_destroy(GTK_WINDOW(widget));
  } else {
    gtk_widget_destroy(widget);
  }
}

GtkWidget* GetDummyWindow() {
  static GtkWidget* window = CreateDummyWindow();
  return window;
}

gfx::Size GetMinimumContentSize(GtkCssContext context) {
  int min_width = 0;
  int min_height = 0;
  if (GtkCheckVersion(4)) {
    // In GTK4, CSS properties like "min-width" and "min-height" are not
    // queryable through gtk_style_context_get.  Use gtk_widget_measure to get
    // the margin box, then subtract margin, border, and padding to recover the
    // content area minimum size.
    gtk_widget_measure(context.widget(), GTK_ORIENTATION_HORIZONTAL, -1,
                       &min_width, nullptr, nullptr, nullptr);
    gtk_widget_measure(context.widget(), GTK_ORIENTATION_VERTICAL, -1,
                       &min_height, nullptr, nullptr, nullptr);
    auto margin = GtkStyleContextGetMargin(context);
    auto border = GtkStyleContextGetBorder(context);
    auto padding = GtkStyleContextGetPadding(context);
    min_width -= margin.width() + border.width() + padding.width();
    min_height -= margin.height() + border.height() + padding.height();
    min_width = std::max(0, min_width);
    min_height = std::max(0, min_height);
  } else {
    GtkStyleContextGet(context, "min-width", &min_width, "min-height",
                       &min_height, nullptr);
  }
  return {min_width, min_height};
}

gfx::Size GetSeparatorSize(bool horizontal) {
  auto widget = TakeGObject(gtk_separator_new(
      horizontal ? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL));
  GtkRequisition natural_size;
  gtk_widget_get_preferred_size(widget, nullptr, &natural_size);
  return {natural_size.width, natural_size.height};
}

float GetDeviceScaleFactor() {
  if (const auto* linux_ui = ui::LinuxUi::instance()) {
    return linux_ui->display_config().primary_scale;
  }
  return 1.0f;
}

int GetXftDpi() {
  int dpi = -1;
  g_object_get(gtk_settings_get_default(), "gtk-xft-dpi", &dpi, nullptr);
  return dpi < 0 ? 0 : dpi;
}

GtkSettings* GetDefaultGtkSettings() {
  return gtk_settings_get_default();
}

double GetFontScale() {
  double resolution = 0;
  if (GtkCheckVersion(4)) {
    // GdkScreen was removed in GTK4.  On GTK4, `gtk-xft-dpi` may be unset
    // (eg. on Wayland without the xdg-desktop-portal Settings interface), in
    // which case the default font scale is used.
    resolution = GetXftDpi() / 1024.0;
  } else {
    // On GTK3, the screen resolution is derived from `gtk-xft-dpi` and
    // additionally scaled by GDK_DPI_SCALE, so it must be preferred over the
    // raw setting.
    resolution = gdk_screen_get_resolution(gdk_screen_get_default());
  }
  const double font_scale = resolution > 0 ? resolution / kDefaultDPI : 1.0;
  // Round to the nearest 1/64th so that UI can losslessly multiply and divide
  // the scale factor.
  return std::round(font_scale * 64) / 64;
}

GdkTexture* GetTextureFromRenderNode(GskRenderNode* node) {
  CHECK(GtkCheckVersion(4), base::NotFatalUntil::M163);
  if (!node) {
    return nullptr;
  }

  auto node_type = gsk_render_node_get_node_type(node);
  if (node_type > GSK_RENDER_NODE_MAX_VALUE) {
    LOG(ERROR) << "Unexpected node type: " << node_type;
    return nullptr;
  }

  switch (node_type) {
    case GSK_TEXTURE_NODE:
      return gsk_texture_node_get_texture(node);
    case GSK_TEXTURE_SCALE_NODE:
      return gsk_texture_scale_node_get_texture(node);
    default:
      break;
  }

  if (auto* texture = GetTextureFromRenderNode(GetRenderNodeChild(node))) {
    return texture;
  }
  for (GskRenderNode* child : GetRenderNodeChildren(node)) {
    if (auto* texture = GetTextureFromRenderNode(child)) {
      return texture;
    }
  }
  return nullptr;
}

double GetOpacityFromContext(GtkStyleContext* context) {
  double opacity = 1;
  if (!GtkCheckVersion(4)) {
    GtkStyleContextGet(context, "opacity", &opacity, nullptr);
    return opacity;
  }

  auto* snapshot = gtk_snapshot_new();
  gtk_snapshot_render_background(snapshot, context, 0, 0, 1, 1);
  if (auto* node = gtk_snapshot_free_to_node(snapshot)) {
    opacity = GetOpacityFromRenderNode(node);
    gsk_render_node_unref(node);
  }
  return opacity;
}

namespace {

base::Lock& GetShutdownLock() {
  static base::NoDestructor<base::Lock> lock;
  return *lock;
}

base::OnceClosure& GetShutdownCb() {
  static base::NoDestructor<base::OnceClosure> shutdown_cb;
  return *shutdown_cb;
}

GLogWriterOutput GtkLogWriter(GLogLevelFlags log_level,
                              const GLogField* fields,
                              gsize n_fields,
                              gpointer user_data) {
  std::string_view log_domain;
  std::string_view message;
  // SAFETY: GLib passes `fields` as an array of `n_fields` elements to the
  // log writer function.
  auto fields_span =
      UNSAFE_BUFFERS(base::span(fields, base::checked_cast<size_t>(n_fields)));
  for (const auto& field : fields_span) {
    if (field.key) {
      std::string_view key(field.key);
      if (key == "GLIB_DOMAIN") {
        if (field.value) {
          const char* val = static_cast<const char*>(field.value);
          // Per GLib's GLogField specification, length < 0 indicates that value
          // is a null-terminated string. If length >= 0, the string is not
          // guaranteed to be null-terminated and length specifies its size.
          // SAFETY: When `field.length >= 0`, GLib guarantees `field.value`
          // points to a buffer of at least `field.length` bytes.
          log_domain = field.length < 0
                           ? std::string_view(val)
                           : UNSAFE_BUFFERS(std::string_view(
                                 val, static_cast<size_t>(field.length)));
        }
      } else if (key == "MESSAGE") {
        if (field.value) {
          const char* val = static_cast<const char*>(field.value);
          // Per GLib's GLogField specification, length < 0 indicates that value
          // is a null-terminated string. If length >= 0, the string is not
          // guaranteed to be null-terminated and length specifies its size.
          // SAFETY: When `field.length >= 0`, GLib guarantees `field.value`
          // points to a buffer of at least `field.length` bytes.
          message = field.length < 0
                        ? std::string_view(val)
                        : UNSAFE_BUFFERS(std::string_view(
                              val, static_cast<size_t>(field.length)));
        }
      }
    }
  }

  if (IsGdkFatalErrorMessage(log_domain, message)) {
    base::OnceClosure cb;
    {
      base::AutoLock lock(GetShutdownLock());
      cb = std::move(GetShutdownCb());
    }
    if (cb) {
      LOG(WARNING) << "GDK lost display connection: \"" << message
                   << "\"; invoking shutdown callback.";
      std::move(cb).Run();
    }
  }

  if (IsIgnoredGdkMessage(log_domain, message)) {
    return G_LOG_WRITER_HANDLED;
  }

  return g_log_writer_default(log_level, fields, n_fields, user_data);
}

}  // namespace

void InstallGtkLogWriter() {
  static bool installed = false;
  if (installed) {
    return;
  }
  installed = true;
  g_log_set_writer_func(GtkLogWriter, nullptr, nullptr);
}

void SetGtkShutdownCb(base::OnceClosure shutdown_cb) {
  // A lock is required because `GtkLogWriter()` may be invoked concurrently
  // from any thread if GLib logs on a worker or driver thread.
  base::AutoLock lock(GetShutdownLock());
  GetShutdownCb() = std::move(shutdown_cb);
}

bool IsGdkFatalErrorMessage(std::string_view log_domain,
                            std::string_view message) {
  if (log_domain != "Gdk") {
    return false;
  }
  // Low-level display connection and fatal IO error messages in GDK are
  // hardcoded English string literals passed directly to g_message() without
  // gettext localization. Therefore, matching English substrings works across
  // all locales.
  constexpr std::string_view kFatalSubstrings[] = {
      "Lost connection to Wayland compositor",
      "dispatching to Wayland display",
      "reading events from display",
      "flushing display",
      "Fatal IO error",
  };
  for (const auto& substring : kFatalSubstrings) {
    if (message.contains(substring)) {
      return true;
    }
  }
  return false;
}

bool IsIgnoredGdkMessage(std::string_view log_domain,
                         std::string_view message) {
  // GTK3 IM modules (e.g. XIM) put key events for the IM client window back on
  // GDK's event queue. Chrome's client windows are foreign GdkWindows, which
  // GDK's user time tracking does not support, so GDK warns on every such key
  // event. The warning is harmless and only spams the log.
  return log_domain == "Gdk" &&
         message.starts_with("gdk_window_set_user_time called on non-toplevel");
}

}  // namespace gtk
