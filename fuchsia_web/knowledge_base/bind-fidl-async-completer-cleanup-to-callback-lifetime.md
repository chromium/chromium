---
name: fuchsia_web/bind-fidl-async-completer-cleanup-to-callback-lifetime
description: "Attach fallback cleanup logic to the async callback lifetime when using FIDL async completers (completer.ToAsync())."
rubric: design
severity: should_fix
---

**Rule.** When handling asynchronous FIDL method responses using an async
completer (`completer.ToAsync()`), attach fallback cleanup logic (such as
checking `completer.is_reply_needed()` and calling `completer.Close(...)`) to
the lifetime of the async callback closure instead of using synchronous
stack-scoped guards. When defining RAII helper structs or closures to manage the
completer's lifecycle, accept the `Completer::Async` object directly (via move
or rvalue reference) and convert via `completer.ToAsync()` explicitly at the
call site, rather than passing a `Completer::Sync&` reference and converting
inside the constructor.

**Why.** Synchronous stack-scoped cleanup guards execute when the initiating
method returns, prematurely closing the channel or dropping the completer before
the asynchronous task completes. Passing `Completer::Async` directly to RAII
lifecycle wrappers makes ownership transfer explicit at the call site, prevents
implicit conversion side effects in constructors, and keeps the wrapper focused
solely on managing the async completer lifecycle.

## Examples

Bad:

```cpp
void ApplicationControllerImpl::GetPrivateMemorySize(
    ApplicationControllerImpl::GetPrivateMemorySizeCompleter::Sync& completer) {
  // Anti-pattern 1: Stack guard executes synchronously when method returns.
  base::ScopedClosureRunner stack_guard(base::BindOnce(
      [](auto& completer) {
        if (completer.is_reply_needed()) {
          completer.Close(ZX_ERR_PEER_CLOSED);
        }
      },
      std::ref(completer)));

  // Anti-pattern 2: RAII struct converts Sync reference inside constructor.
  struct Closer final {
    explicit Closer(GetPrivateMemorySizeCompleter::Sync& completer)
        : completer_(completer.ToAsync()) {}
    ~Closer() {
      if (completer_.is_reply_needed()) {
        completer_.Close(ZX_ERR_PEER_CLOSED);
      }
    }
    GetPrivateMemorySizeCompleter::Async completer_;
  };

  frame_->GetPrivateMemorySize(
      [completer = Closer(completer)](uint64_t size) {});
}
```

Good:

```cpp
void ApplicationControllerImpl::GetPrivateMemorySize(
    ApplicationControllerImpl::GetPrivateMemorySizeCompleter::Sync& completer) {
  // Helper accepts Async completer directly via move; ToAsync() is explicit at call site.
  class AsyncCloser final {
   public:
    explicit AsyncCloser(GetPrivateMemorySizeCompleter::Async completer)
        : completer_(std::move(completer)) {}
    ~AsyncCloser() {
      if (completer_.is_reply_needed()) {
        completer_.Close(ZX_ERR_PEER_CLOSED);
      }
    }
    void Reply(uint64_t private_memory_size) {
      completer_.Reply(private_memory_size);
    }
   private:
    GetPrivateMemorySizeCompleter::Async completer_;
  };

  frame_->GetPrivateMemorySize(
      [completer = AsyncCloser(completer.ToAsync())](uint64_t size) mutable {
        completer.Reply(size);
      });
}
```
