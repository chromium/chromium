## `ProfileIOS`

The class `ProfileIOS` is the `//ios/chrome/browser` specific sub-class of
`web::BrowserState`. All code in `//ios/chrome/browser` must `ProfileIOS*`
instead of `web::BrowserState*`.

The class `ProfileIOS` is used to group all the information about a single user
persona in the Chrome application. There is a secondary `ProfileIOS` that is
used to represent the incognito interaction with the user. This second instance
is usually referred as "off-the-record profile" (shortened as "OTR profile") and
can be identified by the fact that `IsOffTheRecord()` returns `true`.

The class `ProfileIOS` should in general not be modified. If a feature needs
some "persona-level" behaviour and storage, then this should be implemented as a
`KeyedService`. The `KeyedService` are created by the factories and the lifetime
is tied to the `ProfileIOS`.

The `ProfileIOS` instances are owned by the `ProfileManagerIOS` when they are
loaded at runtime. The single `ProfileAttributesStorageIOS` instance stores
information about all the known profiles, even those that are not loaded (thus
no `ProfileIOS` created).

## `ProfileManagerIOS`

The class `ProfileManagerIOS` exposes API to load a profile from disk and to
instantiate a `ProfileIOS` object. The `ProfileIOS` is unloaded when all the
`ScopedProfileKeepAliveIOS` passed to the callback are destroyed.

There is a single `ProfileManagerIOS` instance in the application, owned by the
`ApplicationContext` singleton.

```cpp
class ProfileManagerIOS {
 public:
  // Callback invoked when a Profile has been loaded asynchronously.
  using ProfileLoadedCallback =
      base::OnceCallback<void(ScopedProfileKeepAliveIOS)>;


  // Asynchronously loads a Profile known by `name` if it exists. The callback
  // `created_callback` will be called with the Profile when it has been created
  // (but not yet initialised) and `initialised_callback` will be called once
  // the Profile is fully initialised. Returns true if the Profile exists, false
  // otherwise.
  //
  // In case of failure, `initialized_callback` is invoked with nullptr. The
  // `created_callback` will only be called if the Profile is created, and thus
  // will never receive nullptr but may never be called if the creation is
  // disallowed.
  virtual bool LoadProfileAsync(
      std::string_view name,
      ProfileLoadedCallback initialized_callback,
      ProfileLoadedCallback created_callback = {}) = 0;

  ...
};
```

In general, code should not use the `ProfileManagerIOS` directly to access the
`ProfileIOS` or its attached object, but should be injected the object instead.
The `ProfileManagerIOS` is there for code that needs to act on all currently
loaded profiles, or to create, load, unload, destroy profiles.

## `ProfileAttributesStorageIOS`

The class `ProfileAttributesStorageIOS` stores information about all the known
profiles, even if they are not loaded by `ProfileManagerIOS`. The information
for a single profile is wrapped as a `ProfileAttributesIOS` and can be mutated
even if the profile is not loaded. This class does not expose API to create or
destroy profiles, instead this responsibility is owned by `ProfileManagerIOS`.

There is a special profile referenced as the "personal profile". This profile is
used for all consumer accounts (i.e. non-managed account). This notion is part
of the integration of "multi-profile" in Chrome on iOS, and how profile and
account relate to each other. In general, this is only relevant for code related
to signing-in.

There is a single `ProfileAttributesStorageIOS` instance in the application,
owned by the `ApplicationContext` singleton.

## `Typed{Refcounted,}ProfileKeyedServiceFactory`

The templated classes `Typed{Refcounted,}ProfileKeyedServiceFactory` should be
used as base-classes when writing factories for `{Refcounted,}KeyedService`.
They simplify the declaration of the factories by automatically exposing the
`GetForProfile(...)`, `GetForProfileIfExists(...)` and `GetInstance()` methods.

When writing a new `KeyedService` factory, it is recommended to use separate
`gn` targets for the factory and the service. This separation helps preventing
circular dependencies between services.

### Constructor

The public constructor can only be called by the super class (due to the `key`
parameter whose constructor is private) and the `BuildServiceInstanceFor(...)`
method is the factory that will create the `MyFeatureService`.

The constructor needs to declare dependencies on other service's factory. This
allow the `KeyedService` factories infrastructure to determine the order in
which the objects must be created and destroyed (so that no object is destroyed
while still being used).

The constructor also must pass selection and construction traits to the super
class constructor. Those traits are `ProfileSelection`, `ServiceCreation` and
`TestingCreation`.

- `ProfileSelection` controls how the factory should handle when the method
  `GetForProfile(...)` is called with an OTR profile (the default if not
  specified is `kNoInstanceInIncognito`):

  - `kNoInstanceInIncognito`: OTR profile has no service associated
  - `kRedirectedInIncognito`: OTR profile uses the regular's profile service
  - `kOwnInstanceInIncognito`: OTR profile has its own service instance

- `ServiceCreation` controls when the service is created (the default if not
  specified is `kCreateLazily`)

  - `kCreateLazily`: the instance is created on first access
  - `kCreateWithProfile`: the instance is created when the profile is loaded

- `TestingCreation` controls whether the method `BuildServiceInstanceFor(...)`
  is used when using a `TestProfileIOS` (the default if not specified is
  `kCreateService`)

  - `kCreateService`: create a service for `TestProfileIOS`
  - `kNoServiceForTests`: do not create a service for `TestProfileIOS`

For `TestProfileIOS` it is always possible to override the factory to use by
injecting a callback via `TestProfileIOS::Builder::AddTestingFactory(...)` and
this will override the `TestingCreation` flag.

### `BuildServiceInstanceFor(...)`

The method `BuildServiceInstanceFor(...)` must create the instance of the
service for the given `ProfileIOS&`. The returned value will be cached and
returned by `GetForProfile(...)` until the `ProfileIOS` object is destroyed.

In particular this means that **the method `BuildServiceInstanceFor(...)` must
not use transient state of the `ProfileIOS` to decide whether or not to create
the service instance**. It is valid to check for state that is fixed for the
whole lifetime of the `ProfileIOS` or larger (e.g. checking if a feature flag is
enabled, or if another service exists).

Note that the method **must not check whether the profile is regular or OTR** as
the constructor trait `ProfileSelection` already handle this.

Additionally, the `ProfileIOS` instance **must** not be injected into the newly
created service. Instead, only the necessary dependencies (e.g. other
`KeyedService` instance, the `PrefService*` obtained from the `ProfileIOS`, the
`ProfileIOS` path, ...) should be injected.

Injecting the used objects has the following advantages:

- it is easier to ensure that the dependencies declared in the factory
  constructor are correct by inspecting only the factory (i.e. there is no need
  to check the implementation of the service),

- it is easier to write unit tests for the service, as there is no need to
  create a valid `ProfileIOS` or even to use the `KeyedService` factory
  infrastructure, provided building test double for the injected objects is
  possible,

- this reduces the risk to introduce layering-violation (a `KeyedService` should
  not know about the `KeyedService` factories which live at an higher level).

### Example

The simplest implementation of a factory for `MyFeatureService` would look like
this:

```cpp
#include "ios/chrome/browser/my_feature/model/my_feature_service.h"
#include "ios/chrome/browser/shared/model/profile/typed_profile_keyed_service_factory.h"

// Associates MyFeatureService instance with ProfileIOS.
class MyFeatureServiceFactory final
    : public TypedProfileKeyedServiceFactoryIOS<
        MyFeatureServiceFactory, MyFeatureService> {
 public:
  MyFeatureServiceFactory(PassKey key);

 private:
  // ProfileKeyedServiceFactoryIOS.
  std::unique_ptr<KeyedService>
  BuildServiceInstanceFor(ProfileIOS& profile) final;
};
```

For our `MyFeatureService` we want to have no instance for OTR profile, to
create the profile lazily and have no service for tests, so we would write the
constructor like this:

```cpp
MyFeatureServiceFactory::MyFeatureServiceFactory(PassKey key)
    : TypedProfileKeyedServiceFactoryIOS(
          std::move(key),
          ServiceCreation::kCreateLazily,
          TestingCreation::kNoServiceForTests,
          ProfileSelection::kNoInstanceInIncognito) {
  DependsOn(OtherFeature1Factory::GetInstance());
  DependsOn(OtherFeature2Factory::GetInstance());
}
```

Then the `BuildServiceInstance(...)` method should create an instance of
`MyFeatureService` and inject the dependencies. We can test our feature flag to
determine whether the service should be created or not. Also we can `CHECK(...)`
that the profile is a regular profile (as configured via the `ProfileSelection`
trait).

```cpp
namespace {

std::unique_ptr<KeyedService> CreateMyFeatureService(ProfileIOS& profile) {
  CHECK(!profile.IsOffTheRecord());
  return std::make_unique<MyFeatureServiceImpl>(
      profile.GetStatePath(),
      OtherFeature1Factory::GetForProfile(profile),
      OtherFeature2Factory::GetForProfile(profile));
}

}  // anonymous namespace

std::unique_ptr<KeyedService>
MyFeatureServiceFactory::BuildServiceInstanceFor(ProfileIOS& profile) {
  if (!base::FeatureList::IsEnabled(kMyFeatureFlag)) {
    return nullptr;
  }

  return CreateMyFeatureService(profile);
}
```

Since the factory return `null` during tests, it is also a good idea to move the
construction to an helper function. This allows exposing a static method
`GetDefaultFactory()` to return a `TestingFactory` during tests.

```cpp
class MyFeatureServiceFactory final
    : public TypedProfileKeyedServiceFactoryIOS<
        MyFeatureServiceFactory, MyFeatureService> {
 public:
  MyFeatureServiceFactory(PassKey key);

  // Returns the default factory for use in tests that want to
  // use a MyFeatureService instance.
  static TestingFactory GetDefaultFactory();

 private:
  // ProfileKeyedServiceFactoryIOS.
  std::unique_ptr<KeyedService>
  BuildServiceInstanceFor(ProfileIOS& profile) final;
};
```

The method `GetDefaultFactory()` would then be implemented like this:

```cpp
// static
MyFeatureServiceFactory::TestingFactory
MyFeatureServiceFactory::GetDefaultFactory() {
  return base::BindOnce(&CreateMyFeatureService);
}
```

Since only the method `BuildServiceInstanceFor(...)` checks for the feature
flag, this allows tests to force the creation of the service by injecting a
`TestingFactory`, even if the feature flag is disabled. If this is not wanted,
then the feature flag should be checked in the helper function.

## `TestProfileIOS`

The class `TestProfileIOS` is a test double for `ProfileIOS`. It cannot be
constructed directly. The construction is instead delegated to the helper class
`TestProfileIOS::Builder` which allow configuring the object to be created,
ensuring that all its invariants are valid from the start.

Once the `TestProfileIOS::Builder` is configured, the `TestProfileIOS` is then
created by calling `TestProfileIOS::Builder::Build()` which consumes the builder
object and returns a `std::unique_ptr<TestProfileIOS>`.

The `TestProfileIOS::Builder` is the only object that allow setting callback to
use as `TestingFactory` for a `KeyedService` factory. This is done via the
`AddTestingFactory(...)` method which takes a callback returning a new service
instance. The method `AddTestingFactory(...)` adapts the signature of the
provided callback if the returned value is a sub-class of `KeyedService` or if
the callback takes no parameters.

For example, to inject a `TestingFactory` to create for our `MyFeatureService`
factory, we could do:

```cpp
namespace {

class TestMyFeatureService : public MyFeatureService {
  // Implementation here of a test double for MyFeatureService.
};

}

class OtherFeatureServiceTest : public PlatformTest {
 public:
  OtherFeatureServiceTest() {
    // Inject a fake MyFeatureService as OtherFeatureService requires
    // a valid instance for the tests.
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        MyFeatureServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<TestMyFeatureService>));
    profile_ = std::move(builder).Build();
  }

 private:
  std::unique_ptr<TestProfileIOS> profile_;
};
```

### `LocalState`

Tests that need `LocalState` should use `IOSChromeScopedTestingLocalState`. It
must be declared before the first `TestProfileIOS` or `TestProfileManagerIOS` so
that `LocalState` is initialized before profiles are created and outlives their
destruction.

### Profile `PrefService`

`TestProfileIOS` creates a `sync_preferences::TestingPrefServiceSyncable` with
profile and `KeyedService` prefs registered automatically (accessible via
`GetPrefs()` or `GetTestingPrefService()`).
