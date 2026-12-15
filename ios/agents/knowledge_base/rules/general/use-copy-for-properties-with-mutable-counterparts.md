---
name: ios/use-copy-for-properties-with-mutable-counterparts
description: Specify copy on block properties and on properties of immutable classes with mutable subclasses (even when readonly), and send -copy when storing a parameter of such a class in an ivar or C++ member
rubric: readability
severity: should_fix
citations:
  - path: styleguide/objective-c/objective-c.md
    heading: Chromium Objective-C and Objective-C++ style guide
    quote: Chromium follows the Google Objective-C style guide unless an exception is listed below.
  - path: docs/mac/arc.md
    heading: Objective-C Classes
    quote: '@property(nonatomic, copy) NSArray* childCats;'
---

**Rule.** Specify `copy` on block properties and on properties of immutable
classes with mutable subclasses (such as `NSString`, `NSArray`, `NSDictionary`,
`NSSet`, `NSData`, or `NSAttributedString`). Do not use `strong`, `assign`, or
the default ownership instead, even when the property is `readonly`. When a
method or function stores a parameter of such a class in an ivar or C++ member,
send it `-copy` (`_ivar = [param copy];`).

**Why.** Callers can pass a mutable subclass (such as `NSMutableString` or
`NSMutableArray`) wherever the immutable class is expected. A copy is an
immutable snapshot that the caller's later mutations cannot change. A `readonly`
property synthesizes no setter, so its `copy` attribute only declares the
snapshot, and the code that assigns the ivar must send `-copy`. On a block
property, ARC copies the block whether the attribute is `strong` or `copy`, so
`copy` is the attribute that describes what happens.

## Examples

Bad:

```cpp
// Variant 1: Using `strong` or omitting `copy` on properties whose class has
// a mutable subclass (including `readonly`).
@property(nonatomic, strong) NSString* title;
@property(nonatomic, readonly) NSArray<NSString*>* items;

// Variant 2: Using `strong` instead of `copy` on a block property.
@property(nonatomic, strong) ProceduralBlock completion;

// Variant 3: Assigning directly to a backing ivar in a custom setter.
- (void)setTitle:(NSString*)title {
  _title = title;
  _titleLabel.text = _title;
}

// Variant 4: Assigning directly to a C++ member in Objective-C++.
void FooResourceHolder::SetPayloadData(NSData* data) {
  payload_data_ = data;
}
```

Good:

```cpp
// Variant 1: Specify `copy` on properties whose class has a mutable subclass
// (including `readonly`).
@property(nonatomic, copy) NSString* title;
@property(nonatomic, copy, readonly) NSArray<NSString*>* items;

// Variant 2: Specify `copy` on block properties.
@property(nonatomic, copy) ProceduralBlock completion;

// Variant 3: Send `-copy` when assigning to a backing ivar in a custom setter.
- (void)setTitle:(NSString*)title {
  _title = [title copy];
  _titleLabel.text = _title;
}

// Variant 4: Send `-copy` when assigning to a C++ member in Objective-C++.
void FooResourceHolder::SetPayloadData(NSData* data) {
  payload_data_ = [data copy];
}
```
