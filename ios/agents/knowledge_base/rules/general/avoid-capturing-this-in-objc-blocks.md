---
name: ios/avoid-capturing-this-in-objc-blocks
description: Never capture raw C++ pointers or this in Objective-C blocks; bind a base::WeakPtr callback and convert it with base::CallbackToBlock() instead
rubric: safety
severity: blocking
citations:
  - path: ios/best_practices.md
    heading: Blocks
    quote: Blocks do not manage C++ lifetimes, and calling a C++ member function in a block implicitly captures raw `this`.
  - path: docs/mac/arc.md
    heading: Blocks
    quote: For blocks used in C++ functions, a retain cycle is not a concern, though the use of a `base::WeakPtr<>` might be needed to avoid stale pointers.
  - path: docs/callback.md
    heading: Binding A Class Method With Weak Pointers
    quote: A callback bound using a weak pointer receiver will be automatically cancelled (calling `Run()` becomes a no-op) if the weak pointer is invalidated, e.g. its associated class instance is destroyed.
  - path: docs/callback.md
    heading: Binding A Class Method With Weak Pointers
    quote: Class method callbacks bound to `base::WeakPtr`s must be run on the same sequence on which the object will be destroyed to avoid potential races between object destruction and callback execution.
---

**Rule.** Never capture raw C++ pointers or `this` in Objective-C blocks,
including implicitly by accessing C++ members or calling member functions.
Instead, copy non-pointer values into locals, or bind a `base::WeakPtr<T>` with
`base::BindOnce()`/`base::BindRepeating()` and convert the callback with
`base::CallbackToBlock()`. If the block can run on a different sequence than the
one that destroys the object, first wrap the callback with
`base::BindPostTask()` or `base::BindPostTaskToCurrentDefault()`. Synchronous
test wait blocks (such as `base::test::ios::WaitUntilConditionOrTimeout()`) are
exempt.

**Why.** A block retains captured Objective-C objects but copies a C++ pointer
or `this` as a plain address, which dangles once the object is destroyed. A
callback bound to a `base::WeakPtr<T>` becomes a no-op instead, but only when
run on the sequence that destroys the object. See `ios/best_practices.md#blocks`
and `docs/callback.md#binding-a-class-method-with-weak-pointers`.

## Examples

Bad:

```cpp
// Variant 1: Implicitly capturing `this` via C++ member access and a member
// function call inside an Objective-C block.
void FooClient::FetchItems() {
  [provider_ fetchItemsWithCallback:^(NSArray<FooItem*>* items) {
    fetch_in_progress_ = false;  // Implicitly captures `this`.
    ProcessItems(items);         // Implicitly captures `this`.
  }];
}

// Variant 2: Capturing a raw C++ pointer in an Objective-C block that `_store`
// may run on another queue.
- (void)saveDataForModel:(FooModel*)model {
  [_store saveWithCompletion:^{
    model->OnSaveComplete();
  }];
}
```

Good:

```cpp
// Variant 1: Bind a `base::WeakPtr` callback and convert it with
// `base::CallbackToBlock()`. `provider_` runs its callback on the sequence that
// destroys `FooClient`.
void FooClient::FetchItems() {
  [provider_
      fetchItemsWithCallback:base::CallbackToBlock(base::BindOnce(
                                 &FooClient::OnItemsFetched,
                                 weak_ptr_factory_.GetWeakPtr()))];
}

// Variant 2: Bind a `base::WeakPtr` and post back to the calling sequence,
// which destroys `model`, because `_store` may run the block on another queue.
- (void)saveDataForModel:(FooModel*)model {
  base::OnceClosure completion =
      base::BindOnce(&FooModel::OnSaveComplete, model->GetWeakPtr());
  [_store saveWithCompletion:base::CallbackToBlock(
                                 base::BindPostTaskToCurrentDefault(
                                     std::move(completion)))];
}
```
