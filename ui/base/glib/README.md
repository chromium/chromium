# //ui/base/glib

Small C++ helpers for code that calls GLib, GObject, GIO or GTK C APIs
directly. These APIs use manual reference counting, raw signal handler ids
and C function pointer callbacks; the helpers here make them follow the
usual Chromium ownership and callback patterns.

The directory is only built when `use_glib` is true (Linux desktop builds,
not `//chromecast`). `//ui/base` re-exports it through `public_deps`, so
depending on `//ui/base` is usually enough. `gsettings.h` additionally
requires `use_gio`.

## Contents

* `scoped_gobject.h`: `ScopedGObject<T>`, a `scoped_refptr`-like owner for
  GObject instances. Use `TakeGObject()` for newly created objects (it
  sinks a floating reference) and `WrapGObject()` to add a reference to an
  existing one.
* `scoped_gsignal.h`: `ScopedGSignal` connects a `base::RepeatingCallback`
  to a GObject signal and disconnects it when destroyed (it also copes
  with the instance being finalized first). Prefer it to `g_signal_connect()`
  with raw `this` pointers.
* `glib_callback.h`: `CallGlibWithCallback()` and `WrapGlibOnceCallback()`
  adapt a `base::OnceCallback` to the GLib "callback, user_data,
  GDestroyNotify" convention used by async GIO/GTK functions.
* `glib_cast.h`: `GlibCast()`, a checked cast between GObject types (it
  `CHECK`s `G_TYPE_CHECK_INSTANCE_TYPE`).
* `glib_integers.h`: copies of the GLib integer typedefs (`gint`,
  `gpointer`, ...) so headers can forward declare GLib types without
  including `glib.h`.
* `gsettings.h`: helpers for reading GSettings safely
  (`GSettingsHasKey()`), and `AreGdkWaylandFontSchemasValid()`, which
  checks that GTK3 can be initialized on Wayland without GDK aborting on
  broken font schemas.

## Tests

Unit tests live next to the code (`*_unittest.cc`) and are built into
`ui_base_unittests`:

```
autoninja -C out/Release ui_base_unittests
testing/xvfb.py out/Release/ui_base_unittests \
    --gtest_filter='GlibCallbackTest.*:ScopedGSignalTest.*:GSettingsTest.*'
```

## Related directories

* `//ui/gtk`: the GTK-based `LinuxUi` implementation, the main user of
  these helpers.
* `//ui/linux`: toolkit-independent Linux UI interfaces.
* `//build/config/linux:glib` and `//build/linux:gio_config`: the pkg-config
  targets that provide the GLib and GIO headers and libraries.
