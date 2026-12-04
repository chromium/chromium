# Security Model for //components/autofill/ios

`//components/autofill/ios` connects web content hosted by WebKit to the
cross-platform Autofill component on iOS. It receives form activity messages
sent by JavaScript injected into the frames of a page, extracts forms from
those frames and fills them. Each frame is addressed through a `web::WebFrame`.

This document supplements Chromium's [Security FAQ](/docs/security/faq.md) and
[Security for Agents](/docs/security/security-for-agents.md). It is written
incrementally: it currently documents the invariants below and declares no
component-specific non-bugs. A topic that is absent from this file is not out
of scope.

## Scope

This document applies to `//components/autofill/ios/` and its subdirectories.
It does not apply to the test-only files in these directories (unit tests,
fakes and test helpers).

`web::WebFrame` and `web::WebFramesManager` are implemented in
`//ios/web/js_messaging/`, which is outside the scope of this file. This file
only covers how the code in scope uses them.

## Security Invariants

### Frame lifetime: never use a `web::WebFrame` that may have been destroyed

A `web::WebFrame` is owned by its `web::WebFramesManager` and is destroyed by
`WebFramesManagerImpl::RemoveFrameWithId()`, which runs when the page reports
that a frame became unavailable and when `WebStateImpl::RemoveAllWebFrames()`
drops every frame during a navigation. Web content therefore decides when a
frame is destroyed, for example by removing an `<iframe>` or by navigating.
`web::WebFramesManager` documents that the pointers it returns may be outdated
and that an observer may keep a `web::WebFrame*` only until
`WebFrameBecameUnavailable()`.

Using a `web::WebFrame*` after its frame was destroyed is a use-after-free in
the browser process that a web page can trigger. To prevent it:

1.  **Across asynchronous steps, hold a `base::WeakPtr<web::WebFrame>`.**
    Anything that outlives the current call stack must hold the result of
    `WebFrame::AsWeakPtr()`, never a `web::WebFrame*`, a `raw_ptr` or a
    reference. This covers arguments bound to callbacks, Objective-C block
    captures, data members and instance variables, containers, posted tasks
    and the completion handlers of JavaScript calls, reauthentication and UI.
    Check the `WeakPtr` when the asynchronous step runs and stop the operation
    if it is null.
2.  **Within one synchronous sequence, re-check the frame after any call that
    can run arbitrary code.** A `web::WebFrame*` that was just obtained from
    `web::WebFramesManager`, or received as a parameter, may be used directly
    only while nothing in between can destroy the frame. Observer and delegate
    notifications can do so: they can reach UIKit code that spins a nested run
    loop, which dispatches incoming WebKit script messages synchronously,
    including the one that removes the frame. When such a call sits between
    two uses of the frame, typically in a loop, take a `WeakPtr` before the
    first call and check it before every later use.
3.  **When iterating over frames, do not keep raw pointers across
    iterations.** If the work done for one frame can run arbitrary code, copy
    the frames returned by `WebFramesManager::GetAllWebFrames()` into a
    `std::vector<base::WeakPtr<web::WebFrame>>` first, then check each entry
    before using it.

Storing the frame ID and looking the frame up again with
`WebFramesManager::GetFrameWithId()` before each use, as
`AutofillDriverIOS::web_frame()` does, is an accepted alternative to holding a
`WeakPtr`. The result must be checked for null on every lookup.

```cpp
// Asynchronous step: bind a WeakPtr and check it when the callback runs.
FetchForms(base::BindOnce(
    [](base::WeakPtr<web::WebFrame> frame, Forms forms) {
      if (!frame) {
        return;
      }
      Process(frame.get(), std::move(forms));
    },
    frame->AsWeakPtr()));

// Synchronous sequence: each notification can destroy the frame.
base::WeakPtr<web::WebFrame> weak_frame = frame->AsWeakPtr();
for (auto& observer : observers_) {
  if (!weak_frame) {
    return;
  }
  observer.FormActivityRegistered(web_state, weak_frame.get(), params);
}
```

Existing code that follows these rules:

*   `FormActivityTabHelper::HandleFormActivity()`, `HandleFormRemoval()` and
    `FormSubmissionHandler()` take a `WeakPtr` to the sender frame before
    notifying their observers and stop notifying once it is invalidated.
*   `FormFetchBatcher` stores the frame it extracts forms from as a
    `base::WeakPtr<web::WebFrame>` and completes its batch without touching
    the frame if the frame is gone when the batch runs.
*   `AutofillDriverIOS::ScanForms()` binds `web_frame()->AsWeakPtr()` to its
    form extraction callback and only reports forms if the frame is still
    alive when the callback runs.
