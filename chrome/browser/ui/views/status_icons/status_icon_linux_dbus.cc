// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/status_icons/status_icon_linux_dbus.h"

#include <dbus/dbus-shared.h>

#include <memory>
#include <optional>
#include <string>

#include "base/check_op.h"
#include "base/environment.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/nix/xdg_util.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/numerics/checked_math.h"
#include "base/process/process.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner_thread_mode.h"
#include "base/task/thread_pool.h"
#include "components/dbus/menu/menu.h"
#include "components/dbus/properties/dbus_properties.h"
#include "components/dbus/thread_linux/dbus_thread_linux.h"
#include "components/dbus/utils/bind_weak_ptr_for_export_method.h"
#include "components/dbus/utils/call_method.h"
#include "components/dbus/utils/export_method.h"
#include "components/dbus/utils/signature.h"
#include "components/dbus/utils/variant.h"
#include "content/public/browser/browser_thread.h"
#include "dbus/bus.h"
#include "dbus/exported_object.h"
#include "dbus/message.h"
#include "dbus/object_path.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkData.h"
#include "third_party/skia/include/core/SkStream.h"
#include "third_party/skia/include/svg/SkSVGCanvas.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/models/menu_separator_types.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/gfx/skia_span_util.h"
#include "ui/gfx/vector_icon_utils.h"
#include "ui/linux/status_icon_linux.h"
#include "ui/menus/simple_menu_model.h"

namespace {

// Service names.
const char kServiceStatusNotifierWatcher[] = "org.kde.StatusNotifierWatcher";

// Interfaces.
const char kInterfaceStatusNotifierItem[] = "org.kde.StatusNotifierItem";
const char kInterfaceStatusNotifierItemFreedesktop[] =
    "org.freedesktop.StatusNotifierItem";
const char kInterfaceStatusNotifierWatcher[] = "org.kde.StatusNotifierWatcher";

// Object paths.
const char kPathStatusNotifierItem[] = "/StatusNotifierItem";
const char kPathStatusNotifierWatcher[] = "/StatusNotifierWatcher";
const char kPathDbusMenu[] = "/org/chromium/DbusMenu";

// Methods.
const char kMethodNameHasOwner[] = "NameHasOwner";
const char kMethodRegisterStatusNotifierItem[] = "RegisterStatusNotifierItem";
const char kMethodActivate[] = "Activate";
const char kMethodContextMenu[] = "ContextMenu";
const char kMethodScroll[] = "Scroll";
const char kMethodSecondaryActivate[] = "SecondaryActivate";
const char kMethodGet[] = "Get";
const char kMethodProvideXdgActivationToken[] = "ProvideXdgActivationToken";

// Properties.
const char kPropertyIsStatusNotifierHostRegistered[] =
    "IsStatusNotifierHostRegistered";
const char kPropertyItemIsMenu[] = "ItemIsMenu";
const char kPropertyWindowId[] = "WindowId";
const char kPropertyMenu[] = "Menu";
const char kPropertyAttentionIconName[] = "AttentionIconName";
const char kPropertyAttentionMovieName[] = "AttentionMovieName";
const char kPropertyCategory[] = "Category";
const char kPropertyIconName[] = "IconName";
const char kPropertyIconThemePath[] = "IconThemePath";
const char kPropertyId[] = "Id";
const char kPropertyOverlayIconName[] = "OverlayIconName";
const char kPropertyStatus[] = "Status";
const char kPropertyTitle[] = "Title";
const char kPropertyAttentionIconPixmap[] = "AttentionIconPixmap";
const char kPropertyIconPixmap[] = "IconPixmap";
const char kPropertyOverlayIconPixmap[] = "OverlayIconPixmap";
const char kPropertyToolTip[] = "ToolTip";

// Signals.
const char kSignalNewIcon[] = "NewIcon";
const char kSignalNewIconThemePath[] = "NewIconThemePath";
const char kSignalNewToolTip[] = "NewToolTip";
const char kSignalStatusNotifierHostRegistered[] =
    "StatusNotifierHostRegistered";

// Property values.
const char kPropertyValueCategory[] = "ApplicationStatus";
const char kPropertyValueStatus[] = "Active";

// GTK recolors any "-symbolic" SVG with the foreground color, but KDE's
// KIconLoader only recolors elements that use currentColor, by replacing the
// "current-color-scheme" stylesheet with one that sets the color of the
// "ColorScheme-Text" class. Wrap the contents of the root <svg> element in such
// a group so the icon follows the panel color on both.
std::string MakeSvgSymbolic(std::string svg) {
  const size_t root_start = svg.find("<svg");
  const size_t root_end = svg.find('>', root_start);
  const size_t root_close = svg.rfind("</svg>");
  if (root_end == std::string::npos || root_close == std::string::npos ||
      root_close < root_end) {
    return svg;
  }
  svg.insert(root_close, "</g>");
  svg.insert(root_end + 1,
             "<style id=\"current-color-scheme\" type=\"text/css\">"
             ".ColorScheme-Text { color:#000000; }</style>"
             "<g class=\"ColorScheme-Text\" fill=\"currentColor\">");
  return svg;
}

int NextServiceId() {
  static int status_icon_count = 0;
  return ++status_icon_count;
}

std::string PropertyIdFromId(int service_id) {
  return "chrome_status_icon_" + base::NumberToString(service_id);
}

using DbusImage = std::tuple</*width=*/int32_t,
                             /*height=*/int32_t,
                             /*pixels=*/std::vector<uint8_t>>;

std::vector<DbusImage> MakeDbusImage(const gfx::ImageSkia& image) {
  const SkBitmap* bitmap = image.bitmap();
  int width = bitmap->width();
  int height = bitmap->height();
  std::vector<uint8_t> color_data;
  auto size = base::CheckedNumeric<size_t>(4) * width * height;
  color_data.reserve(size.ValueOrDie());
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      SkColor color = bitmap->getColor(x, y);
      color_data.push_back(SkColorGetA(color));
      color_data.push_back(SkColorGetR(color));
      color_data.push_back(SkColorGetG(color));
      color_data.push_back(SkColorGetB(color));
    }
  }
  std::vector<DbusImage> images;
  images.emplace_back(width, height, std::move(color_data));
  return images;
}

using DbusToolTip = std::tuple</*icon=*/std::string,
                               /*image=*/std::vector<DbusImage>,
                               /*title=*/std::string,
                               /*subtitle=*/std::string>;

DbusToolTip MakeDbusToolTip(const std::string& text) {
  return {"", {}, text, ""};
}

bool ShouldWriteIconToFile() {
  auto env = base::Environment::Create();
  switch (base::nix::GetDesktopEnvironment(env.get())) {
    case base::nix::DESKTOP_ENVIRONMENT_GNOME:
      // gnome-shell-extension-appindicator doesn't downsize icons when they're
      // given as DBus pixmaps.  But it does when icons are given as files.
    case base::nix::DESKTOP_ENVIRONMENT_PANTHEON:
      // wingpanel-indicator-ayatana only supports file icons.
      return true;
    case base::nix::DESKTOP_ENVIRONMENT_OTHER:
    case base::nix::DESKTOP_ENVIRONMENT_CINNAMON:
    case base::nix::DESKTOP_ENVIRONMENT_DEEPIN:
    case base::nix::DESKTOP_ENVIRONMENT_KDE3:
    case base::nix::DESKTOP_ENVIRONMENT_KDE4:
    case base::nix::DESKTOP_ENVIRONMENT_KDE5:
    case base::nix::DESKTOP_ENVIRONMENT_KDE6:
    case base::nix::DESKTOP_ENVIRONMENT_UKUI:
    case base::nix::DESKTOP_ENVIRONMENT_UNITY:
    case base::nix::DESKTOP_ENVIRONMENT_XFCE:
    case base::nix::DESKTOP_ENVIRONMENT_LXQT:
    case base::nix::DESKTOP_ENVIRONMENT_COSMIC:
      return false;
  }
  NOTREACHED();
}

base::FilePath WriteIconFile(size_t icon_file_id,
                             scoped_refptr<base::RefCountedMemory> data,
                             bool is_vector_icon) {
  // Some StatusNotifierHosts require both the theme directory and icon name to
  // change in order to update, so we need a new temporary directory and a
  // unique base name for the file.
  base::FilePath temp_dir;
  if (!base::CreateNewTempDirectory("", &temp_dir)) {
    return {};
  }

  // If this is a gfx::VectorIcon, the icon will be colored with the theme
  // foreground color. The icon must be named with the "-symbolic" suffix to
  // indicate this. See: https://wiki.gnome.org/Design/OS/SymbolicIcons
  const char* suffix = is_vector_icon ? "-symbolic.svg" : ".png";
  base::FilePath file_path = temp_dir.Append(
      "status_icon_" + base::NumberToString(icon_file_id) + suffix);
  if (!base::WriteFile(file_path, *data)) {
    base::DeletePathRecursively(temp_dir);
    return {};
  }

  return file_path;
}

bool g_shared_bus_in_use = false;

scoped_refptr<dbus::Bus> CreateSessionBus() {
  dbus::Bus::Options options;
  options.bus_type = dbus::Bus::SESSION;
  options.connection_type = dbus::Bus::PRIVATE;
  options.dbus_task_runner = base::ThreadPool::CreateSingleThreadTaskRunner(
      {base::MayBlock(), base::TaskPriority::USER_BLOCKING},
      base::SingleThreadTaskRunnerThreadMode::SHARED);
  return base::MakeRefCounted<dbus::Bus>(std::move(options));
}

scoped_refptr<dbus::Bus> GetBusForNewStatusIcon() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (!g_shared_bus_in_use) {
    g_shared_bus_in_use = true;
    return dbus_thread_linux::GetSharedSessionBus();
  }
  return CreateSessionBus();
}

}  // namespace

StatusIconLinuxDbus::StatusIconLinuxDbus()
    : StatusIconLinuxDbus(GetBusForNewStatusIcon()) {}

StatusIconLinuxDbus::StatusIconLinuxDbus(scoped_refptr<dbus::Bus> bus)
    : bus_(std::move(bus)),
      should_write_icon_to_file_(ShouldWriteIconToFile()),
      icon_task_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN})) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (bus_) {
    CheckStatusNotifierWatcherHasOwner();
  }
}

void StatusIconLinuxDbus::SetImage(const gfx::ImageSkia& image) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  SetImageImpl(image, /*send_signals=*/true);
}

void StatusIconLinuxDbus::SetIcon(const gfx::VectorIcon& icon) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (properties_.empty()) {
    return;
  }

  const int size = gfx::GetDefaultSizeOfVectorIcon(icon);
  SkDynamicMemoryWStream svg_stream;
  // Scope these variables so the stream gets flushed before detaching the data.
  {
    SkRect bounds = SkRect::MakeIWH(size, size);
    std::unique_ptr<SkCanvas> svg_canvas =
        SkSVGCanvas::Make(bounds, &svg_stream);
    cc::SkiaPaintCanvas paint_canvas(svg_canvas.get());
    gfx::Canvas gfx_canvas(&paint_canvas, 1);
    gfx::PaintVectorIcon(&gfx_canvas, icon, SK_ColorBLACK);
  }
  sk_sp<SkData> svg_data = svg_stream.detachAsData();
  auto data = base::MakeRefCounted<base::RefCountedString>(MakeSvgSymbolic(
      std::string(base::as_string_view(gfx::SkDataToSpan(svg_data)))));

  icon_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(WriteIconFile, icon_file_id_++, data,
                     /*is_vector_icon=*/true),
      base::BindOnce(&StatusIconLinuxDbus::OnIconFileWritten, this));
}

void StatusIconLinuxDbus::SetToolTip(const std::u16string& tool_tip) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (properties_.empty()) {
    return;
  }

  UpdateMenuImpl(delegate_->GetMenuModel(), true);

  SetProperty<"(sa(iiay)ss)">(
      kPropertyToolTip,
      MakeDbusToolTip(base::UTF16ToUTF8(delegate_->GetToolTip())));
  if (item_) {
    for (const char* interface : {kInterfaceStatusNotifierItem,
                                  kInterfaceStatusNotifierItemFreedesktop}) {
      dbus::Signal signal(interface, kSignalNewToolTip);
      item_->SendSignal(&signal);
    }
  }
}

void StatusIconLinuxDbus::UpdatePlatformContextMenu(ui::MenuModel* model) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  UpdateMenuImpl(model, true);
}

void StatusIconLinuxDbus::RefreshPlatformContextMenu() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  // Only properties of existing items changed (other changes go through
  // UpdatePlatformContextMenu()), so send the new properties instead of
  // rebuilding the menu.
  if (!menu_) {
    return;
  }
  menu_->AllMenuItemsPropertiesUpdated();
  // The views fallback menu caches item state, so recreate it on next use.
  menu_runner_.reset();
}

void StatusIconLinuxDbus::ExecuteCommand(int command_id, int event_flags) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  CHECK_EQ(command_id, 0, base::NotFatalUntil::M162);
  delegate_->OnClick();
}

StatusIconLinuxDbus::~StatusIconLinuxDbus() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  CleanupIconFile();

  if (menu_) {
    menu_.reset();
  }
  item_ = nullptr;
  watcher_ = nullptr;

  if (bus_) {
    if (bus_ == dbus_thread_linux::GetSharedSessionBus()) {
      g_shared_bus_in_use = false;
      bus_->UnregisterExportedObject(dbus::ObjectPath(kPathStatusNotifierItem));
      bus_->UnregisterExportedObject(dbus::ObjectPath(kPathDbusMenu));
    } else {
      bus_->GetDBusTaskRunner()->PostTask(
          FROM_HERE,
          base::BindOnce(
              [](scoped_refptr<dbus::Bus> bus) { bus->ShutdownAndBlock(); },
              bus_));
    }
  }
}

void StatusIconLinuxDbus::CheckStatusNotifierWatcherHasOwner() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  // Watch for the StatusNotifierWatcher and a StatusNotifierHost to appear
  // before checking whether they exist. The match rules are added on the D-Bus
  // thread before the NameHasOwner call is sent, so no change is missed.
  watcher_ = bus_->GetObjectProxy(kServiceStatusNotifierWatcher,
                                  dbus::ObjectPath(kPathStatusNotifierWatcher));
  watcher_->SetNameOwnerChangedCallback(
      base::BindRepeating(&StatusIconLinuxDbus::OnNameOwnerChangedReceived,
                          weak_factory_.GetWeakPtr()));
  watcher_->ConnectToSignal(
      kInterfaceStatusNotifierWatcher, kSignalStatusNotifierHostRegistered,
      base::BindRepeating(&StatusIconLinuxDbus::OnHostRegisteredSignal,
                          weak_factory_.GetWeakPtr()),
      base::DoNothing());

  dbus::ObjectProxy* bus_proxy =
      bus_->GetObjectProxy(DBUS_SERVICE_DBUS, dbus::ObjectPath(DBUS_PATH_DBUS));
  dbus_utils::CallMethod<"s", "b">(
      bus_proxy, DBUS_INTERFACE_DBUS, kMethodNameHasOwner,
      base::BindOnce(&StatusIconLinuxDbus::OnNameHasOwnerResponse,
                     weak_factory_.GetWeakPtr()),
      kServiceStatusNotifierWatcher);
}

void StatusIconLinuxDbus::OnNameHasOwnerResponse(
    dbus_utils::CallMethodResultSig<"b"> response) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (!response.has_value()) {
    OnInitializationFailed();
    return;
  }
  if (!std::get<0>(*response)) {
    // Wait for OnNameOwnerChangedReceived().
    DelayInitialization();
    return;
  }

  CheckStatusNotifierHostRegistered();
}

void StatusIconLinuxDbus::CheckStatusNotifierHostRegistered() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  dbus_utils::CallMethod<"ss", "v">(
      watcher_, DBUS_INTERFACE_PROPERTIES, kMethodGet,
      base::BindOnce(&StatusIconLinuxDbus::OnHostRegisteredResponse,
                     weak_factory_.GetWeakPtr()),
      kInterfaceStatusNotifierWatcher, kPropertyIsStatusNotifierHostRegistered);
}

void StatusIconLinuxDbus::OnHostRegisteredResponse(
    dbus_utils::CallMethodResultSig<"v"> response) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (item_) {
    // Initialization was already started by an earlier response.
    return;
  }

  std::optional<bool> registered;
  if (response.has_value()) {
    registered = std::move(std::get<0>(*response)).Take<bool>();
  }
  if (!registered.value_or(false)) {
    // No StatusNotifierHost yet. An error response is treated the same way,
    // since it usually means the StatusNotifierWatcher exited after
    // NameHasOwner; a new one is noticed by OnNameOwnerChangedReceived(). Wait
    // for OnHostRegisteredSignal() or OnNameOwnerChangedReceived().
    DelayInitialization();
    return;
  }

  service_id_ = NextServiceId();

  service_name_ = bus_->GetConnectionName();

  item_ = bus_->GetExportedObject(dbus::ObjectPath(kPathStatusNotifierItem));

  for (const char* interface : {kInterfaceStatusNotifierItem,
                                kInterfaceStatusNotifierItemFreedesktop}) {
    dbus_utils::ExportMethod<"ii", "">(
        item_, interface, kMethodActivate,
        dbus_utils::BindWeakPtrForExportMethod(&StatusIconLinuxDbus::OnActivate,
                                               weak_factory_.GetWeakPtr()),
        base::DoNothing());
    dbus_utils::ExportMethod<"ii", "">(
        item_, interface, kMethodContextMenu,
        dbus_utils::BindWeakPtrForExportMethod(
            &StatusIconLinuxDbus::OnContextMenu, weak_factory_.GetWeakPtr()),
        base::DoNothing());
    dbus_utils::ExportMethod<"is", "">(
        item_, interface, kMethodScroll,
        dbus_utils::BindWeakPtrForExportMethod(&StatusIconLinuxDbus::OnScroll,
                                               weak_factory_.GetWeakPtr()),
        base::DoNothing());
    dbus_utils::ExportMethod<"ii", "">(
        item_, interface, kMethodSecondaryActivate,
        dbus_utils::BindWeakPtrForExportMethod(
            &StatusIconLinuxDbus::OnSecondaryActivate,
            weak_factory_.GetWeakPtr()),
        base::DoNothing());
    dbus_utils::ExportMethod<"s", "">(
        item_, interface, kMethodProvideXdgActivationToken,
        dbus_utils::BindWeakPtrForExportMethod(
            &StatusIconLinuxDbus::OnProvideXdgActivationToken,
            weak_factory_.GetWeakPtr()),
        base::DoNothing());
  }

  item_->ExportMethod(DBUS_INTERFACE_PROPERTIES, "Get",
                      base::BindRepeating(&StatusIconLinuxDbus::OnGetProperty,
                                          weak_factory_.GetWeakPtr()),
                      base::DoNothing());
  item_->ExportMethod(
      DBUS_INTERFACE_PROPERTIES, "GetAll",
      base::BindRepeating(&StatusIconLinuxDbus::OnGetAllProperties,
                          weak_factory_.GetWeakPtr()),
      base::DoNothing());

  menu_ = std::make_unique<DbusMenu>(
      bus_->GetExportedObject(dbus::ObjectPath(kPathDbusMenu)),
      base::BindOnce(&StatusIconLinuxDbus::OnInitialized,
                     weak_factory_.GetWeakPtr()));
  UpdateMenuImpl(delegate_->GetMenuModel(), false);

  // Initialize properties map. `kPropertyItemIsMenu` is set by
  // UpdateMenuImpl().
  SetProperty<"i">(kPropertyWindowId, 0, false);
  SetProperty<"o">(kPropertyMenu, dbus::ObjectPath(kPathDbusMenu), false);
  SetProperty<"s">(kPropertyAttentionIconName, "", false);
  SetProperty<"s">(kPropertyAttentionMovieName, "", false);
  SetProperty<"s">(kPropertyCategory, kPropertyValueCategory, false);
  SetProperty<"s">(kPropertyId, PropertyIdFromId(service_id_), false);
  SetProperty<"s">(kPropertyOverlayIconName, "", false);
  SetProperty<"s">(kPropertyStatus, kPropertyValueStatus, false);
  SetProperty<"s">(kPropertyTitle, "", false);
  SetProperty<"a(iiay)">(kPropertyAttentionIconPixmap, {}, false);
  SetProperty<"a(iiay)">(kPropertyOverlayIconPixmap, {}, false);
  SetProperty<"(sa(iiay)ss)">(
      kPropertyToolTip,
      MakeDbusToolTip(base::UTF16ToUTF8(delegate_->GetToolTip())), false);

  if (delegate_->GetIcon() && !delegate_->GetIcon()->is_empty()) {
    SetIcon(*delegate_->GetIcon());
  } else if (!delegate_->GetImage().isNull()) {
    SetImageImpl(delegate_->GetImage(), /*send_signals=*/false);
  }
}

void StatusIconLinuxDbus::OnInitialized(bool success) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (!success) {
    OnInitializationFailed();
    return;
  }

  initialized_ = true;
  RegisterStatusNotifierItem();
}

void StatusIconLinuxDbus::RegisterStatusNotifierItem() {
  dbus_utils::CallMethod<"s", "">(
      watcher_, kInterfaceStatusNotifierWatcher,
      kMethodRegisterStatusNotifierItem,
      base::BindOnce(&StatusIconLinuxDbus::OnRegistered,
                     weak_factory_.GetWeakPtr()),
      service_name_);
}

void StatusIconLinuxDbus::OnRegistered(
    dbus_utils::CallMethodResultSig<""> response) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (!response.has_value()) {
    OnInitializationFailed();
    return;
  }

  initialization_delayed_ = false;
  delegate_->OnImplInitialized();
}

void StatusIconLinuxDbus::OnNameOwnerChangedReceived(
    const std::string& old_owner,
    const std::string& new_owner) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (new_owner.empty()) {
    return;
  }
  if (initialized_) {
    // Re-register the item with the new StatusNotifierWatcher.
    RegisterStatusNotifierItem();
  } else if (!item_) {
    // A StatusNotifierWatcher appeared before initialization started.
    CheckStatusNotifierHostRegistered();
  }
}

void StatusIconLinuxDbus::OnHostRegisteredSignal(dbus::Signal* signal) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (!item_) {
    CheckStatusNotifierHostRegistered();
  }
}

void StatusIconLinuxDbus::DelayInitialization() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (initialization_delayed_) {
    return;
  }
  initialization_delayed_ = true;
  delegate_->OnImplInitializationDelayed();
}

void StatusIconLinuxDbus::OnInitializationFailed() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  // While initialization is delayed, the delegate may use a fallback icon. Stay
  // inactive instead of failing so the delegate keeps it. No state needs to be
  // reset for a later attempt: a failed RegisterStatusNotifierItem call is
  // retried when a new StatusNotifierWatcher appears, since |initialized_|
  // stays set. A failure to export the menu isn't caused by the
  // StatusNotifierWatcher and isn't retried.
  if (!initialization_delayed_) {
    delegate_->OnImplInitializationFailed();
  }
}

dbus_utils::ExportMethodResult<> StatusIconLinuxDbus::OnActivate(int32_t x,
                                                                 int32_t y) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  delegate_->OnClick();
  return std::make_tuple();
}

dbus_utils::ExportMethodResult<> StatusIconLinuxDbus::OnContextMenu(int32_t x,
                                                                    int32_t y) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (!menu_runner_) {
    menu_runner_ = std::make_unique<views::MenuRunner>(
        concat_menu_.get(), views::MenuRunner::HAS_MNEMONICS |
                                views::MenuRunner::CONTEXT_MENU |
                                views::MenuRunner::FIXED_ANCHOR);
  }
  menu_runner_->RunMenuAt(
      nullptr, nullptr, gfx::Rect(gfx::Point(x, y), gfx::Size()),
      views::MenuAnchorPosition::kTopRight, ui::mojom::MenuSourceType::kMouse);
  return std::make_tuple();
}

dbus_utils::ExportMethodResult<> StatusIconLinuxDbus::OnScroll(
    int32_t delta,
    std::string orientation) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  // Ignore scroll events.
  return std::make_tuple();
}

dbus_utils::ExportMethodResult<> StatusIconLinuxDbus::OnSecondaryActivate(
    int32_t x,
    int32_t y) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  // gnome-shell-extension-appindicator requires a double-click to activate
  // which is non-obvious, so allow middle-click to activate which is slightly
  // more obvious.
  delegate_->OnClick();
  return std::make_tuple();
}

dbus_utils::ExportMethodResult<>
StatusIconLinuxDbus::OnProvideXdgActivationToken(std::string token) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  base::nix::SetActivationToken(token);
  return std::make_tuple();
}

void StatusIconLinuxDbus::UpdateMenuImpl(ui::MenuModel* model,
                                         bool send_signal) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (!menu_) {
    return;
  }

  if (!model) {
    empty_menu_ = std::make_unique<ui::SimpleMenuModel>(nullptr);
    model = empty_menu_.get();
  }

  // `menu_` keeps a raw pointer to `click_action_menu_`. Clear that pointer.
  menu_->SetModel(nullptr, /*send_signal=*/false);
  click_action_menu_ = std::make_unique<ui::SimpleMenuModel>(this);
  if (delegate_->HasClickAction() && !delegate_->GetToolTip().empty()) {
    click_action_menu_->AddItem(0, delegate_->GetToolTip());
    if (model->GetItemCount()) {
      click_action_menu_->AddSeparator(ui::MenuSeparatorType::NORMAL_SEPARATOR);
    }
  }

  concat_menu_ =
      std::make_unique<ConcatMenuModel>(click_action_menu_.get(), model);
  menu_->SetModel(concat_menu_.get(), send_signal);
  menu_runner_.reset();

  // Without a click action, Activate() does nothing, so ask the host to show
  // the menu on a primary click instead. Like the click action item above,
  // this assumes observers are added before the menu or tool tip is set, which
  // holds for all callers.
  SetProperty<"b">(kPropertyItemIsMenu, !delegate_->HasClickAction(),
                   send_signal);
}

void StatusIconLinuxDbus::OnGetProperty(
    dbus::MethodCall* method_call,
    dbus::ExportedObject::ResponseSender response_sender) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  dbus::MessageReader reader(method_call);
  std::string interface;
  std::string property_name;
  if (!reader.PopString(&interface) || !reader.PopString(&property_name)) {
    std::move(response_sender).Run(nullptr);
    return;
  }

  if (interface != kInterfaceStatusNotifierItem &&
      interface != kInterfaceStatusNotifierItemFreedesktop) {
    std::move(response_sender).Run(nullptr);
    return;
  }

  auto prop_it = properties_.find(property_name);
  if (prop_it == properties_.end()) {
    std::move(response_sender).Run(nullptr);
    return;
  }

  std::unique_ptr<dbus::Response> response =
      dbus::Response::FromMethodCall(method_call);
  dbus::MessageWriter writer(response.get());
  prop_it->second.Write(writer);
  std::move(response_sender).Run(std::move(response));
}

void StatusIconLinuxDbus::OnGetAllProperties(
    dbus::MethodCall* method_call,
    dbus::ExportedObject::ResponseSender response_sender) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  dbus::MessageReader reader(method_call);
  std::string interface;
  if (!reader.PopString(&interface)) {
    std::move(response_sender).Run(nullptr);
    return;
  }

  // The D-Bus specification allows an empty interface_name in GetAll to
  // request properties across all interfaces.
  if (interface != kInterfaceStatusNotifierItem &&
      interface != kInterfaceStatusNotifierItemFreedesktop &&
      !interface.empty()) {
    std::move(response_sender).Run(nullptr);
    return;
  }

  std::unique_ptr<dbus::Response> response =
      dbus::Response::FromMethodCall(method_call);
  dbus::MessageWriter writer(response.get());

  dbus_utils::WriteValue(writer, properties_);
  std::move(response_sender).Run(std::move(response));
}

void StatusIconLinuxDbus::SetImageImpl(const gfx::ImageSkia& image,
                                       bool send_signals) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (properties_.empty()) {
    return;
  }

  if (should_write_icon_to_file_) {
    icon_task_runner_->PostTaskAndReplyWithResult(
        FROM_HERE,
        base::BindOnce(WriteIconFile, icon_file_id_++,
                       gfx::Image(image).As1xPNGBytes(),
                       /*is_vector_icon=*/false),
        base::BindOnce(&StatusIconLinuxDbus::OnIconFileWritten, this));
  } else {
    SetProperty<"a(iiay)">(kPropertyIconPixmap, MakeDbusImage(image),
                           send_signals);
    if (send_signals && item_) {
      for (const char* interface : {kInterfaceStatusNotifierItem,
                                    kInterfaceStatusNotifierItemFreedesktop}) {
        dbus::Signal signal(interface, kSignalNewIcon);
        item_->SendSignal(&signal);
      }
    }
  }
}

void StatusIconLinuxDbus::OnIconFileWritten(const base::FilePath& icon_file) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  CleanupIconFile();
  icon_file_ = icon_file;
  if (icon_file_.empty()) {
    return;
  }

  SetProperty<"s">(kPropertyIconThemePath, icon_file_.DirName().value(), false);
  SetProperty<"s">(kPropertyIconName,
                   icon_file_.BaseName().RemoveExtension().value(), false);

  if (item_) {
    for (const char* interface : {kInterfaceStatusNotifierItem,
                                  kInterfaceStatusNotifierItemFreedesktop}) {
      dbus::Signal new_icon_theme_path_signal(interface,
                                              kSignalNewIconThemePath);
      dbus::MessageWriter writer(&new_icon_theme_path_signal);
      writer.AppendString(icon_file_.DirName().value());
      item_->SendSignal(&new_icon_theme_path_signal);
      dbus::Signal new_icon_signal(interface, kSignalNewIcon);
      item_->SendSignal(&new_icon_signal);
    }
  }
}

void StatusIconLinuxDbus::CleanupIconFile() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);
  if (!icon_file_.empty()) {
    icon_task_runner_->PostTask(
        FROM_HERE,
        (base::GetDeletePathRecursivelyCallback(icon_file_.DirName())));
  }
}

void StatusIconLinuxDbus::PropertyUpdated(const std::string& property_name) {
  if (!item_) {
    return;
  }

  for (const char* interface : {kInterfaceStatusNotifierItem,
                                kInterfaceStatusNotifierItemFreedesktop}) {
    dbus::Signal signal(DBUS_INTERFACE_PROPERTIES, "PropertiesChanged");
    dbus::MessageWriter writer(&signal);
    writer.AppendString(interface);

    // Changed properties.
    dbus::MessageWriter array_writer(nullptr);
    writer.OpenArray("{sv}", &array_writer);
    dbus::MessageWriter dict_entry_writer(nullptr);
    array_writer.OpenDictEntry(&dict_entry_writer);
    dict_entry_writer.AppendString(property_name);
    properties_[property_name].Write(dict_entry_writer);
    array_writer.CloseContainer(&dict_entry_writer);
    writer.CloseContainer(&array_writer);

    // Invalidated properties.
    writer.AppendArrayOfStrings({});

    item_->SendSignal(&signal);
  }
}
