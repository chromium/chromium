// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_WIDGET_SCOPED_WIDGET_H_
#define UI_VIEWS_WIDGET_SCOPED_WIDGET_H_

#include <concepts>
#include <cstddef>
#include <memory>
#include <optional>

#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "ui/views/view.h"
#include "ui/views/views_export.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

namespace webui_dialog {
class ChromeWebUIDialog;
}  // namespace webui_dialog

namespace views {

class BubbleDialogDelegate;

// Owns a `CLIENT_OWNS_WIDGET` `Widget`, and optionally its `WidgetDelegate`,
// destroying both when the window closes.
//
// When closed, `on_close` runs with the close reason before the widget is
// destroyed. Destroying or reassigning this handle inside `on_close` is safe.
//
// An owned `WidgetDelegate` is deleted on a subsequent task after the widget is
// destroyed so it always outlives the widget. When a View-derived delegate is
// passed to `Create`, the widget's View tree takes ownership of it instead.
//
// To dismiss the widget while the owner stays alive, call `Close`. Pass
// `call_callback = false` to clear this handle, close the window immediately
// without running `on_close`, and defer destruction to a subsequent task.
// Destroying this handle closes and destroys the widget immediately without
// running `on_close`.
//
// For widgets with no owner, use `ShowSelfOwned` or `OwnSelfUntilClosed`.
class VIEWS_EXPORT ScopedWidget {
 public:
  using OnCloseCallback = Widget::ClosedCallback;

  class AdoptPassKey {
   private:
    friend class BubbleDialogDelegate;
    friend class ScopedWidget;
    friend class ScopedWidgetTest;
    friend class ::webui_dialog::ChromeWebUIDialog;

    AdoptPassKey() = default;
  };

  ScopedWidget();

  ScopedWidget(ScopedWidget&& other) noexcept;
  ScopedWidget& operator=(ScopedWidget&& other) noexcept;

  ~ScopedWidget();

  // Creates a `CLIENT_OWNS_WIDGET` `Widget` and takes ownership of `delegate`.
  // View-derived delegates are transferred to the widget's View tree instead.
  // `params.delegate` must be null.
  static ScopedWidget Create(Widget::InitParams params,
                             std::unique_ptr<WidgetDelegate> delegate,
                             OnCloseCallback on_close = base::DoNothing());

  // Creates a `CLIENT_OWNS_WIDGET` `Widget` whose `delegate` is owned by the
  // caller and outlives this `ScopedWidget`.
  static ScopedWidget CreateWithUnownedDelegate(
      Widget::InitParams params,
      WidgetDelegate* delegate,
      OnCloseCallback on_close = base::DoNothing());

  // Adopts an existing `CLIENT_OWNS_WIDGET` `Widget` and optional owned
  // `WidgetDelegate`. Passkey-protected for migration purposes.
  static ScopedWidget Adopt(AdoptPassKey,
                            std::unique_ptr<Widget> widget,
                            std::unique_ptr<WidgetDelegate> owned_delegate,
                            OnCloseCallback on_close = base::DoNothing());

  // Rejects View-derived delegates owned by the View tree. Use
  // `AdoptWithUnownedDelegate` instead.
  template <typename T>
    requires std::derived_from<T, WidgetDelegate> && std::derived_from<T, View>
  static ScopedWidget Adopt(AdoptPassKey,
                            std::unique_ptr<Widget> widget,
                            std::unique_ptr<T> owned_delegate,
                            OnCloseCallback on_close = base::DoNothing()) =
      delete;

  // Adopts an existing `CLIENT_OWNS_WIDGET` `Widget` whose delegate is owned by
  // the caller or the View tree. Passkey-protected for migration purposes.
  static ScopedWidget AdoptWithUnownedDelegate(
      AdoptPassKey,
      std::unique_ptr<Widget> widget,
      OnCloseCallback on_close = base::DoNothing());

  // Creates, shows, and retains an ownerless widget until it closes.
  static void ShowSelfOwned(Widget::InitParams params,
                            std::unique_ptr<WidgetDelegate> delegate,
                            OnCloseCallback on_close = base::DoNothing());

  // Transfers ownership of `widget` to itself until it closes without calling
  // `Show`. Use for ownerless widgets returned by a helper factory or that need
  // setup before handing off ownership. Any close callback set at creation
  // still runs when the widget closes.
  static void OwnSelfUntilClosed(ScopedWidget widget);

  // Closes the widget with `reason`. When `call_callback` is true, posts a
  // non-nestable task to close the widget and run `on_close`. When false,
  // clears this handle and closes the window immediately without running
  // `on_close`, deferring widget destruction to a non-nestable task.
  void Close(Widget::ClosedReason reason = Widget::ClosedReason::kUnspecified,
             bool call_callback = true);

  Widget* get() const { return widget_.get(); }
  Widget& operator*() const { return *widget_; }
  Widget* operator->() const { return widget_.get(); }
  explicit operator bool() const { return widget_ != nullptr; }

  friend bool operator==(const ScopedWidget& lhs, std::nullptr_t) {
    return !lhs;
  }

 private:
  ScopedWidget(std::unique_ptr<Widget> widget,
               std::unique_ptr<WidgetDelegate> owned_delegate,
               OnCloseCallback on_close);

  void BindCloseCallback();
  void PostCloseTask(Widget::ClosedReason reason);
  void ExecuteDeferredClose(Widget::ClosedReason reason);
  void OnCloseRequested(Widget::ClosedReason reason);
  void DestroyWidgetAndScheduleDelegate();

  std::unique_ptr<WidgetDelegate> owned_delegate_;
  std::unique_ptr<Widget> widget_;
  OnCloseCallback on_close_;
  bool in_close_callback_ = false;
  std::optional<Widget::ClosedReason> pending_close_reason_;
  base::WeakPtrFactory<ScopedWidget> weak_ptr_factory_{this};
};

}  // namespace views

#endif  // UI_VIEWS_WIDGET_SCOPED_WIDGET_H_
