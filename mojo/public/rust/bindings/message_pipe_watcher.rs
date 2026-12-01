// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! This modules defines the `MessagePipeWatcher` type, which wraps one end of a
//! Mojo message pipe, and calls a user-provided function whenever it receives a
//! message.

chromium::import! {
    "//mojo/public/rust/system";
    "//base:sequenced_task_runner";
}

use sequenced_task_runner::SequencedTaskRunnerHandle;
use system::message::{ReadableWithHandlesMessage, SendableMessage};
use system::message_pipe::MessageEndpoint;
use system::mojo_types::MojoResult;
use system::trap::{ArmResult, HandleSignals, Trap, TrapError, TrapEvent, TriggerCondition};

// TODO(crbug.com/470438844): Replace some/all of the std::sync imports with
// chromium sequenced equivalents once those are implemented (figure out which,
// if any, need to be replaced).
// TODO(crbug.com/477584253): Replace std::sync with std::nonpoison if there are
// any non-sequenced versions remaining.
use std::sync::{Arc, Mutex, MutexGuard, Weak};

/// A message pipe endpoint that can send or receive messages. Whenever it
/// receives a message, it invokes a user-provided function with the raw bytes
/// of that message.
///
/// If the other end of pipe is closed, then the watcher will execute its
/// disconnect handler if one is set.
pub struct MessagePipeWatcher {
    // The watcher needs to share its state with the callback that processes
    // messages, so it can read from the endpoint, set the disconnect handler,
    // and so on. Therefore, we store the state in a sub-struct so we can
    // wrap it all in the same Arc.
    shared_state: Arc<MessagePipeWatcherState>,
}

// Stores the shared contents of the watcher type.
struct MessagePipeWatcherState {
    trap: Trap,
    endpoint: MessageEndpoint,
    // The sequence that the user's handlers run on.
    runner: SequencedTaskRunnerHandle,
    // Both can be accessed off the handler's sequence, so they need regular
    // mutexes.
    pause_info: Mutex<PauseInfo>,
    disconnect_info: Mutex<DisconnectInfo>,
    // The user-provided callback to run for each message that arrives. This
    // is only ever run on-sequence, so it should be replaced with a sequenced
    // Mutex once we implement those.
    message_handler: Mutex<Box<dyn MessagePipeWatcherHandler>>,
}

impl MessagePipeWatcherState {
    fn lock_pause_info(&self) -> MutexGuard<'_, PauseInfo> {
        self.pause_info.lock().expect("pause_info should never be poisoned")
    }
}

/// Tracks whether processing is enabled and whether the trap is already
/// armed or has an event task outstanding.
///
/// Pausing doesn't affect the trap. It stops the watcher from reading
/// messages from the pipe. When `begin_processing` rearms the trap,
/// an unread message triggers a new task to handle it.
/// A disconnect task likewise defers delivery until processing resumes.
struct PauseInfo {
    // Set by begin_processing and cleared by pause_processing.
    processing_enabled: bool,
    // Set before arming the trap and cleared when its message or disconnect
    // task finishes. While set, another call to begin_processing must not arm
    // the trap a second time.
    arm_or_task_pending: bool,
}

/// Implementation detail for the MessagePipeWatcher. Stores information related
/// to the pipe becoming disconnected, specifically:
/// 1. Whether it's currently connected, and (if so)
/// 2. What handler (if any) to run should it become disconnected.
enum DisconnectInfo {
    ConnectedNoHandler,
    ConnectedWithHandler(Box<dyn FnOnce() + Send + 'static>),
    Disconnected,
}

/// This struct is passed as an argument to the MessagePipeWatcher's handler.
/// It contains a weak reference to the underlying pipe which can only be used
/// to send a response.
pub struct ResponseSender {
    state_weak: Weak<MessagePipeWatcherState>,
}

/// Send a message through the underlying pipe. This function just forwards
/// MessageEndpoint::write from the underlying endpoint.
impl ResponseSender {
    /// Send a message through the underlying pipe, if possible.
    ///
    /// Returns true iff the message was successfully sent. This can only fail
    /// if one or both sides of the pipe have been closed.
    pub fn try_send_response(&self, msg: SendableMessage) -> bool {
        if let Some(state) = self.state_weak.upgrade() {
            return state.endpoint.write(msg).is_ok();
        }
        return false;
    }
}

/// This is a convenience trait describing the handler executed by a
/// `MessagePipeWatcher` whenever it receives a message. Because it might be
/// executed on any thread after any amount of time, it must be `Send` and
/// `'static`. It is automatically implemented for all appropriate objects.
///
/// The handler must be a function with no return type whose arguments are:
/// 1. The output of `MessageEndpoint::read`. See that method's documentation
///    for information about `method_handler`'s input type.
/// 2. A (weak) reference to the endpoint in question, so the handler can send a
///    response if it wishes.
pub trait MessagePipeWatcherHandler:
    FnMut(ReadableWithHandlesMessage, ResponseSender) + Send + 'static
{
}

impl<T> MessagePipeWatcherHandler for T where
    T: FnMut(ReadableWithHandlesMessage, ResponseSender) + Send + 'static
{
}

impl MessagePipeWatcher {
    /// Create a new MessagePipeWatcher which schedules `message_handler` on
    /// the default sequence whenever the endpoint receives a new message.
    ///
    /// When invoked, `message_handler` is passed the output of
    /// `MessageEndpoint::read`. See that method's documentation for
    /// information about `method_handler`'s input type.
    ///
    /// If the other end of the pipe becomes disconnected, `disconnect_handler`
    /// will be scheduled on `runner` after all previously received messages.
    /// After that point, no more handlers will ever be scheduled for this
    /// watcher.
    ///
    /// If `begin_processing_immediately` is false, the watcher will not
    /// process any notifications until `begin_processing` is called.
    ///
    /// May fail if the system has run out of resources to allocate new Mojo
    /// handles.
    pub fn new(
        endpoint: MessageEndpoint,
        message_handler: impl MessagePipeWatcherHandler,
        disconnect_handler: Option<Box<dyn FnOnce() + Send + 'static>>,
        begin_processing_immediately: bool,
    ) -> Option<Self> {
        Self::new_with_runner(
            endpoint,
            SequencedTaskRunnerHandle::get_current_default().expect(concat!(
                "Must be called in a context with a default SequencedTaskRunner.\n",
                "Use MessagePipeWatcher::new_with_runner instead to provide one explicitly."
            )),
            message_handler,
            disconnect_handler,
            begin_processing_immediately,
        )
    }

    /// Create a new MessagePipeWatcher which schedules `message_handler` on
    /// `runner` (as opposed to the default sequence) whenever `endpoint`
    /// receives a new message.
    ///
    /// When invoked, `message_handler` is passed the output of
    /// `MessageEndpoint::read`. See that method's documentation for
    /// information about `method_handler`'s input type.
    ///
    /// If the other end of the pipe becomes disconnected, `disconnect_handler`
    /// will be scheduled on `runner` after all previously received messages.
    /// After that point, no more handlers will ever be scheduled for this
    /// watcher.
    ///
    /// If `begin_processing_immediately` is false, the watcher will not
    /// process any notifications until `begin_processing` is called.
    ///
    /// May fail if the system has run out of resources to allocate new Mojo
    /// handles.
    pub fn new_with_runner(
        endpoint: MessageEndpoint,
        runner: SequencedTaskRunnerHandle,
        message_handler: impl MessagePipeWatcherHandler,
        disconnect_handler: Option<Box<dyn FnOnce() + Send + 'static>>,
        begin_processing_immediately: bool,
    ) -> Option<Self> {
        // The main goal of this function is to construct a closure which reads
        // from the `endpoint` and schedules `message_handler` on `runner`.

        let trap = Trap::new().ok()?;

        let disconnect_info = match disconnect_handler {
            None => DisconnectInfo::ConnectedNoHandler,
            Some(f) => DisconnectInfo::ConnectedWithHandler(f),
        };

        let watcher_state = Arc::new(MessagePipeWatcherState {
            trap,
            endpoint,
            runner: runner.clone(),
            pause_info: Mutex::new(PauseInfo {
                processing_enabled: begin_processing_immediately,
                arm_or_task_pending: false,
            }),
            message_handler: Mutex::new(Box::new(message_handler)),
            disconnect_info: Mutex::new(disconnect_info),
        });

        // Lifetime considerations:
        // The following variables are `move`d into the closure:
        // - `watcher_state` is weak because the ownership logically belongs
        //   only to the watcher (we don't want to read them after the watcher
        //   dies).
        // - `runner` is moved directly so that we can guarantee it survives
        //   until the trap is dropped. We can't rely on `get_current_default`
        //   in the trap handler because it can run on any thread.
        let watcher_state_weak = Arc::downgrade(&watcher_state);

        let trigger_handler = move |trap_event: &TrapEvent| {
            Self::process_trap_event(trap_event, &watcher_state_weak, &runner)
        };

        // Define when we trigger the trap (whenever we get a new message)
        let trigger_signals: HandleSignals = HandleSignals::READABLE;
        let trigger_condition: TriggerCondition = TriggerCondition::TriggerWhenSatisfied;

        // We only ever have one trigger, so there's no need to remember its ID.
        let _trigger_id = watcher_state.trap.add_trigger(
            &watcher_state.endpoint,
            trigger_signals,
            trigger_condition,
            trigger_handler,
        );

        if begin_processing_immediately {
            Self::try_arm(&watcher_state);
        }
        Some(Self { shared_state: watcher_state })
    }

    /// Begin processing incoming messages and scheduling handlers. This is
    /// also how to resume after calling `pause_processing`. It does nothing if
    /// we're already processing messages.
    ///
    /// Unlike `pause_processing`, this may be called from any sequence.
    pub fn begin_processing(&self) {
        self.shared_state.lock_pause_info().processing_enabled = true;
        Self::try_arm(&self.shared_state);
    }

    /// Stop processing incoming messages until `begin_processing` is called.
    /// Messages that arrive in the meantime stay in the pipe, and are passed to
    /// the message handler in order once processing begins again. The
    /// disconnect handler is delayed in the same way.
    ///
    /// This must be called on the sequence that the handlers run on. It may be
    /// called from inside the message handler, in which case no more messages
    /// are processed after the handler returns.
    ///
    /// This has no effect on sending messages.
    pub fn pause_processing(&self) {
        // Pause on the handler's sequence so a read cannot race this call.
        assert!(self.shared_state.runner.runs_tasks_in_current_sequence());
        self.shared_state.lock_pause_info().processing_enabled = false;
    }

    /// Send a message through the underlying pipe. This function just forwards
    /// MessageEndpoint::write from the underlying endpoint.
    ///
    /// # Possible Error Codes:
    /// - `FailedPrecondition`: If the other end of the message pipe is closed.
    pub fn send_message(&self, msg: SendableMessage) -> MojoResult<()> {
        self.shared_state.endpoint.write(msg)
    }

    /// Check if the watcher is currently connected
    pub fn is_connected(&self) -> bool {
        !(matches!(
            *self
                .shared_state
                .disconnect_info
                .lock()
                .expect("disconnect_info should never be poisoned"),
            DisconnectInfo::Disconnected
        ))
    }

    /// This is the function that we pass to the underlying trap. It is executed
    /// once for each incoming message.
    /// 1. Parse the trap event, and
    /// 2. Post a task to handle it, which invokes either the user's callback or
    ///    the disconnect handler.
    ///
    /// The posted task is responsible for rearming the trap, so we won't post
    /// any more tasks until it's processed. The alternative would be looping
    /// through all blocking events here, which could keep this thread busy for
    /// an arbitrary amount of time.
    ///
    /// Note that since traps expect a function which takes only a TrapEvent, we
    /// actually wrap this function in a closure which owns the latter three
    /// arguments. This ensure that the handler function and task runner
    /// stay alive until all triggers are processed.
    fn process_trap_event(
        trap_event: &TrapEvent,
        watcher_state_weak: &Weak<MessagePipeWatcherState>,
        runner: &SequencedTaskRunnerHandle,
    ) {
        let state_weak = watcher_state_weak.clone();
        match trap_event.result() {
            Ok(()) => {
                // There's a new message for us to read, so post a task to
                // handle it.
                runner.post_task(move || Self::handle_message_on_sequence(state_weak));
            }
            Err(TrapError::Cancelled) => {
                // This indicates the trigger was cancelled, which can only
                // happen if we're tearing down the watcher. So no need to do
                // anything.
            }
            Err(TrapError::FailedPrecondition) => {
                // This indicates the underlying pipe was shut down for some
                // reason, so post a task to call the disconnect handler. We
                // can't just post the handler itself, because it has to wait
                // if we're paused.
                runner.post_task(move || Self::handle_disconnect_on_sequence(state_weak));
            }
        }
    }

    /// The tasks that we post call this before they do any work. If it returns
    /// true then we're paused, and the task must return without reading from
    /// the pipe or invoking any handlers.
    fn stop_if_paused(watcher_state: &MessagePipeWatcherState) -> bool {
        let mut pause_info = watcher_state.lock_pause_info();
        if !pause_info.processing_enabled {
            // The task is about to return without rearming the trap, so
            // `begin_processing` will have to do that instead.
            pause_info.arm_or_task_pending = false;
        }
        !pause_info.processing_enabled
    }

    /// This is the task that we post to the sequenced task runner as a result
    /// of the trap handler firing. Its job is to:
    /// 1. Check that we haven't been paused
    /// 2. Read the next message from the pipe
    /// 3. Invoke the user callback on that message
    /// 4. Re-arm the trap.
    ///
    /// If the trap fails to rearm due to blocking events, this will call
    /// `process_trap_event`, which will post a task that calls
    /// `handle_message_on_sequence` all over again.
    fn handle_message_on_sequence(watcher_state_weak: Weak<MessagePipeWatcherState>) {
        let Some(watcher_state) = watcher_state_weak.upgrade() else {
            // If we can't get the watcher state, then it must have just been
            // dropped, so just finish here.
            return;
        };

        if Self::stop_if_paused(&watcher_state) {
            // Leave the message in the pipe. When begin_processing rearms
            // the trap, it will post a new task to read it.
            return;
        }

        // Read the message from the pipe and pass it to the user's callback.
        {
            let msg = watcher_state
                .endpoint
                .read()
                .expect("Tried to read a message but there wasn't one");
            let response_sender = ResponseSender { state_weak: watcher_state_weak };
            let mut message_handler = watcher_state
                .message_handler
                .try_lock()
                // This function is run on-sequence, so try_lock should always succeed
                .expect("Sequence-bound mutex was locked or poisoned");
            message_handler(msg, response_sender);
        }

        // This task is done, so rearm the trap for the next message. This won't
        // do anything if the user's callback paused us.
        watcher_state.lock_pause_info().arm_or_task_pending = false;
        Self::try_arm(&watcher_state);
    }

    /// This is the task that we post to the sequenced task runner when the trap
    /// tells us that the pipe was shut down. Its job is to:
    /// 1. Check that we haven't been paused
    /// 2. Mark the watcher as disconnected
    /// 3. Invoke the disconnect handler, if there is one.
    ///
    /// It doesn't rearm the trap, because there will never be another message.
    fn handle_disconnect_on_sequence(watcher_state_weak: Weak<MessagePipeWatcherState>) {
        let Some(watcher_state) = watcher_state_weak.upgrade() else {
            // If we can't get the watcher state, then it must have just been
            // dropped, so just finish here.
            return;
        };

        if Self::stop_if_paused(&watcher_state) {
            return;
        }

        // Retrieve the current info and set it to "Disconnected"
        let disconnect_info = std::mem::replace(
            &mut *watcher_state
                .disconnect_info
                .lock()
                .expect("disconnect_info should never be poisoned"),
            DisconnectInfo::Disconnected,
        );

        if let DisconnectInfo::ConnectedWithHandler(handler) = disconnect_info {
            handler();
        }

        // This task is done, and we didn't rearm the trap.
        watcher_state.lock_pause_info().arm_or_task_pending = false;
    }

    /// Try to rearm the trap. If there are blocking events, instead post a task
    /// to handle the first one of them (which will recursively post tasks to
    /// handle the remainder over time).
    ///
    /// Does nothing if the watcher is paused or is already trying to re-arm.
    fn try_arm(watcher_state: &Arc<MessagePipeWatcherState>) {
        {
            let mut pause_info = watcher_state.lock_pause_info();
            if !pause_info.processing_enabled || pause_info.arm_or_task_pending {
                return;
            }
            pause_info.arm_or_task_pending = true;
        }

        if let ArmResult::BlockingEvents(vec) = watcher_state.trap.arm() {
            Self::process_trap_event(
                &vec[0],
                &Arc::downgrade(watcher_state),
                &watcher_state.runner,
            );
        }
    }
}
