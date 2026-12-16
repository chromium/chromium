# OCR

`OcrServiceHandler` starts the OCR service of Screen AI when it is needed and
connects its clients to it. `OcrServiceHandlerFactory` gives the handler of a
browser context. Clients use `OpticalCharacterRecognizer`, which takes the
handler and sends the images to the service.

See `chrome/browser/screen_ai/README.md` for how to use OCR.
