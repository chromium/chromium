# Qt

This directory implements `ui::LinuxUi` and `ui::LinuxUiTheme` on top of Qt
for Linux desktops that use Qt, such as KDE Plasma and LXQt. It supplies
system colors, fonts, and other appearance settings, and the native file
picker.

## Design

Chrome does not link against Qt directly. The code is split in two:

* `qt_ui.cc` and the other files in the `:qt` component are ordinary Chrome
  code. They depend only on the C++ interface in `qt_interface.h`.
* `qt_shim.cc` builds into `libqt5_shim.so` and `libqt6_shim.so`. These shared
  libraries link against the system Qt and the system libstdc++, and they must
  not depend on `//base` or Chrome's libc++. Chrome types such as
  `std::string` cannot be passed across this boundary, which is why
  `qt_interface.h` defines its own `qt::String` and `qt::Buffer` types.

At runtime, `qt::CreateQtUi()` loads one of the shims with `dlopen()` and gets
a `qt::QtInterface` from the exported `CreateQtInterface` function. If Qt is
not installed, the shim fails to load and Chrome falls back to GTK or the
fallback UI.

## Selecting the backend

`ui/linux/linux_ui_factory.cc` picks the UI backend. Qt is the default on
KDE, LXQt, and other Qt-based desktops; `--ui-toolkit=qt` forces it
elsewhere.

The Qt 6 shim is preferred on KDE 6 and the Qt 5 shim everywhere else. Either
falls back to the other if it fails to load. `--qt-version=5` or
`--qt-version=6` overrides the choice.

## Building

`use_qt5` and `use_qt6` in `qt.gni` control which shims are built. Both are
on by default for Linux builds that use the sysroot.

The shim needs Qt's `moc` output for `qt_shim.h`. With the sysroot, the build
uses the checked-in `qt5_shim_moc.cc` and `qt6_shim_moc.cc`, so `moc` is not
needed at build time. After changing `qt_shim.h`, regenerate these files with
`gen_qt_shim_moc.sh`. Without the sysroot, `moc` runs at build time; set
`moc_qt5_path` and `moc_qt6_path` to the directories that contain the matching
`moc`.

## Testing

```
autoninja -C out/Default qt_unittests
testing/xvfb.py out/Default/qt_unittests
```

Run Chrome with `--ui-toolkit=qt` (and optionally `--qt-version=5` or `6`)
to try the Qt backend outside KDE.
