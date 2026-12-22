// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/input_monitor/local_hotkey_input_monitor_mac.h"

#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <Foundation/Foundation.h>
#include <unistd.h>

#include <cstdint>
#include <utility>

#include "base/apple/scoped_cftyperef.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/sequence_checker.h"
#include "base/task/single_thread_task_runner.h"
#include "remoting/host/input_monitor/local_hotkey_input_monitor.h"

namespace remoting {

bool IsLocalDisconnectHotkeyEvent(CGEventType type, CGEventRef event) {
  if (!event || type != kCGEventKeyDown) {
    return false;
  }

  if (CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode) !=
      kVK_Escape) {
    return false;
  }

  // Require exactly Control+Option among the modifiers a user can combine with
  // Escape, matching the Windows `RegisterHotKey(MOD_CONTROL | MOD_ALT)`
  // shortcut. Caps Lock, Fn and device-dependent bits are ignored.
  constexpr CGEventFlags kRelevantModifiers =
      kCGEventFlagMaskControl | kCGEventFlagMaskAlternate |
      kCGEventFlagMaskShift | kCGEventFlagMaskCommand;
  constexpr CGEventFlags kRequiredModifiers =
      kCGEventFlagMaskControl | kCGEventFlagMaskAlternate;
  if ((CGEventGetFlags(event) & kRelevantModifiers) != kRequiredModifiers) {
    return false;
  }

  // Ignore events injected by this CRD host process on behalf of the remote
  // user (see `LocalKeyboardInputMonitorMac`).
  // TODO(crbug.com/499082867): `pid != getpid()` assumes `InputInjectorMac` and
  // this monitor share a process. Once the macOS host moves to a multi-process
  // architecture where keyboard hooks run in a separate privileged process,
  // switch to cross-process remote-event filtering (e.g. tagging injected
  // events via `kCGEventSourceUserData` or checking the injector PID) so remote
  // input cannot trigger the local disconnect shortcut.
  int64_t pid = CGEventGetIntegerValueField(event, kCGEventSourceUnixProcessID);
  return pid != getpid();
}

namespace {

class LocalHotkeyInputMonitorMac : public LocalHotkeyInputMonitor {
 public:
  // Invoked by LocalHotkeyInputMonitorManager.
  class EventHandler {
   public:
    virtual ~EventHandler() = default;

    virtual void OnDisconnectShortcut() = 0;
  };

  LocalHotkeyInputMonitorMac(
      scoped_refptr<base::SingleThreadTaskRunner> caller_task_runner,
      scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner,
      base::OnceClosure disconnect_callback);

  LocalHotkeyInputMonitorMac(const LocalHotkeyInputMonitorMac&) = delete;
  LocalHotkeyInputMonitorMac& operator=(const LocalHotkeyInputMonitorMac&) =
      delete;

  ~LocalHotkeyInputMonitorMac() override;

 private:
  // The implementation resides in LocalHotkeyInputMonitorMac::Core class.
  class Core;
  scoped_refptr<Core> core_;

  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace
}  // namespace remoting

@interface LocalHotkeyInputMonitorManager : NSObject

- (instancetype)initWithMonitor:
    (remoting::LocalHotkeyInputMonitorMac::EventHandler*)monitor
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Called when the disconnect shortcut is detected.
- (void)disconnectShortcutPressed;

// Re-enables the event tap after the system disables it, falling back to an
// app-local event monitor if re-enabling fails.
- (void)reEnableEventTap;

// Must be called when the LocalHotkeyInputMonitorManager is no longer needed.
- (void)invalidate;

@end

@interface LocalHotkeyInputMonitorManager ()
- (void)destroyEventTap;
- (void)installLocalEventMonitor;
@end

namespace {

CGEventRef LocalHotkeyEvent([[maybe_unused]] CGEventTapProxy proxy,
                            CGEventType type,
                            CGEventRef event,
                            void* context) {
  LocalHotkeyInputMonitorManager* manager =
      (__bridge LocalHotkeyInputMonitorManager*)context;
  if (type == kCGEventTapDisabledByTimeout ||
      type == kCGEventTapDisabledByUserInput) {
    [manager reEnableEventTap];
    return event;
  }

  if (remoting::IsLocalDisconnectHotkeyEvent(type, event)) {
    [manager disconnectShortcutPressed];
  }
  return event;
}

}  // namespace

@implementation LocalHotkeyInputMonitorManager {
  base::apple::ScopedCFTypeRef<CFMachPortRef> _eventTap;
  base::apple::ScopedCFTypeRef<CFRunLoopSourceRef> _eventTapRunLoopSource;
  id __strong _localEventMonitor;

  raw_ptr<remoting::LocalHotkeyInputMonitorMac::EventHandler> _monitor;
}

- (instancetype)initWithMonitor:
    (remoting::LocalHotkeyInputMonitorMac::EventHandler*)monitor {
  if ((self = [super init])) {
    _monitor = monitor;

    // The host is an agent app (`LSUIElement`) whose windows, including the
    // privacy overlay, normally do not become key, so an app-local `NSEvent`
    // monitor misses the shortcut whenever another app is active. Watch for it
    // in a session-level event tap instead. The tap is listen-only so that a
    // busy UI thread cannot delay keyboard input system-wide; as a result, the
    // shortcut is also delivered to the active app.
    // TODO(crbug.com/499082867): Revisit this once the macOS multi-process
    // architecture lands: attaching the keyboard hook via a privileged process
    // (and off the UI runloop) will let us use an active hook to consume the
    // disconnect shortcut instead of leaking it to the foreground app, avoid
    // relying on the ineffective app-local `NSEvent` fallback, and consolidate
    // the multiple duplicate `kCGEventKeyDown` taps currently registered on
    // `CFRunLoopGetMain()`.
    _eventTap.reset(CGEventTapCreate(kCGSessionEventTap, kCGHeadInsertEventTap,
                                     kCGEventTapOptionListenOnly,
                                     CGEventMaskBit(kCGEventKeyDown),
                                     LocalHotkeyEvent, (__bridge void*)self));
    if (_eventTap) {
      _eventTapRunLoopSource.reset(
          CFMachPortCreateRunLoopSource(nullptr, _eventTap.get(), 0));
      if (_eventTapRunLoopSource) {
        CFRunLoopAddSource(CFRunLoopGetMain(), _eventTapRunLoopSource.get(),
                           kCFRunLoopCommonModes);
      } else {
        LOG(ERROR) << "CFMachPortCreateRunLoopSource failed for the disconnect "
                   << "shortcut; falling back to an app-local event monitor.";
        [self destroyEventTap];
        [self installLocalEventMonitor];
      }
    } else {
      // Creating the tap fails without the Input Monitoring or Accessibility
      // permission. Fall back to an app-local monitor, which only sees the
      // shortcut while this app is active.
      LOG(ERROR) << "CGEventTapCreate failed for the disconnect shortcut; "
                 << "falling back to an app-local event monitor.";
      [self installLocalEventMonitor];
    }
  }
  return self;
}

- (void)disconnectShortcutPressed {
  if (_monitor) {
    _monitor->OnDisconnectShortcut();
  }
}

- (void)reEnableEventTap {
  if (!_eventTap || !_monitor) {
    return;
  }
  CGEventTapEnable(_eventTap.get(), true);
  if (!CGEventTapIsEnabled(_eventTap.get())) {
    LOG(ERROR) << "Failed to re-enable the disconnect shortcut event tap; "
               << "falling back to an app-local event monitor.";
    [self destroyEventTap];
    [self installLocalEventMonitor];
  }
}

- (void)destroyEventTap {
  if (_eventTapRunLoopSource) {
    CFRunLoopRemoveSource(CFRunLoopGetMain(), _eventTapRunLoopSource.get(),
                          kCFRunLoopCommonModes);
    _eventTapRunLoopSource.reset();
  }
  if (_eventTap) {
    CFMachPortInvalidate(_eventTap.get());
    _eventTap.reset();
  }
}

- (void)installLocalEventMonitor {
  if (_localEventMonitor) {
    return;
  }
  LocalHotkeyInputMonitorManager* __weak weakSelf = self;
  auto eventHandler = ^NSEvent*(NSEvent* event) {
    LocalHotkeyInputMonitorManager* strongSelf = weakSelf;
    if (strongSelf && remoting::IsLocalDisconnectHotkeyEvent(kCGEventKeyDown,
                                                             event.CGEvent)) {
      [strongSelf disconnectShortcutPressed];

      // Stop the event propagation.
      return nil;
    }

    // Otherwise, let the event continue propagating.
    return event;
  };
  _localEventMonitor =
      [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown
                                            handler:eventHandler];
}

- (void)invalidate {
  [self destroyEventTap];
  if (_localEventMonitor) {
    [NSEvent removeMonitor:_localEventMonitor];
    _localEventMonitor = nil;
  }
  _monitor = nullptr;
}

- (void)dealloc {
  [self invalidate];
}

@end

namespace remoting {
namespace {

class LocalHotkeyInputMonitorMac::Core
    : public base::RefCountedThreadSafe<Core>,
      public EventHandler {
 public:
  Core(scoped_refptr<base::SingleThreadTaskRunner> caller_task_runner,
       scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner,
       base::OnceClosure disconnect_callback);

  Core(const Core&) = delete;
  Core& operator=(const Core&) = delete;

  void Start();
  void Stop();

 private:
  friend class base::RefCountedThreadSafe<Core>;
  ~Core() override;

  void StartOnUiThread();
  void StopOnUiThread();

  // EventHandler interface.
  void OnDisconnectShortcut() override;

  // Task runner on which public methods of this class must be called.
  scoped_refptr<base::SingleThreadTaskRunner> caller_task_runner_;

  // Task runner on which |manager_| is created and destroyed.
  scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner_;

  LocalHotkeyInputMonitorManager* __strong manager_;

  // Invoked in the |caller_task_runner_| thread to report session disconnect
  // requests.
  base::OnceClosure disconnect_callback_;
};

LocalHotkeyInputMonitorMac::LocalHotkeyInputMonitorMac(
    scoped_refptr<base::SingleThreadTaskRunner> caller_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner,
    base::OnceClosure disconnect_callback)
    : core_(new Core(caller_task_runner,
                     ui_task_runner,
                     std::move(disconnect_callback))) {
  core_->Start();
}

LocalHotkeyInputMonitorMac::~LocalHotkeyInputMonitorMac() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  core_->Stop();
}

LocalHotkeyInputMonitorMac::Core::Core(
    scoped_refptr<base::SingleThreadTaskRunner> caller_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner,
    base::OnceClosure disconnect_callback)
    : caller_task_runner_(caller_task_runner),
      ui_task_runner_(ui_task_runner),
      disconnect_callback_(std::move(disconnect_callback)) {
  DCHECK(disconnect_callback_);
}

void LocalHotkeyInputMonitorMac::Core::Start() {
  DCHECK(caller_task_runner_->BelongsToCurrentThread());

  ui_task_runner_->PostTask(FROM_HERE,
                            base::BindOnce(&Core::StartOnUiThread, this));
}

void LocalHotkeyInputMonitorMac::Core::Stop() {
  DCHECK(caller_task_runner_->BelongsToCurrentThread());

  ui_task_runner_->PostTask(FROM_HERE,
                            base::BindOnce(&Core::StopOnUiThread, this));
}

LocalHotkeyInputMonitorMac::Core::~Core() {
  DCHECK_EQ(manager_, nil);
}

void LocalHotkeyInputMonitorMac::Core::StartOnUiThread() {
  DCHECK(ui_task_runner_->BelongsToCurrentThread());

  manager_ = [[LocalHotkeyInputMonitorManager alloc] initWithMonitor:this];
}

void LocalHotkeyInputMonitorMac::Core::StopOnUiThread() {
  DCHECK(ui_task_runner_->BelongsToCurrentThread());

  [manager_ invalidate];
  manager_ = nil;
}

void LocalHotkeyInputMonitorMac::Core::OnDisconnectShortcut() {
  if (disconnect_callback_) {
    caller_task_runner_->PostTask(FROM_HERE, std::move(disconnect_callback_));
  }
}

}  // namespace

std::unique_ptr<LocalHotkeyInputMonitor> LocalHotkeyInputMonitor::Create(
    scoped_refptr<base::SingleThreadTaskRunner> caller_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> input_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> ui_task_runner,
    base::OnceClosure disconnect_callback) {
  return std::make_unique<LocalHotkeyInputMonitorMac>(
      caller_task_runner, ui_task_runner, std::move(disconnect_callback));
}

}  // namespace remoting
