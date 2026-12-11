# Screen AI service handlers: shared code

`ScreenAIServiceHandlerBase` is the base class of the Screen AI service
handlers. It starts the service process, gives it the Screen AI library and
the model files, and stops using the service for some time after a crash.

`ScreenAILibraryProvider` is the interface through which the handlers get the
library. The code that downloads and installs the library implements it. In
Chrome this code is in `chrome/browser/screen_ai`.

See `chrome/browser/screen_ai/README.md` for how to use the services.
