# Shared Libraries on Android
This doc outlines some tricks / gotchas / features of how we ship native code in
Chrome on Android.

[TOC]

## Library Packaging
Chrome and WebView ship as separate apps, each with its own native library.
Monochrome (MonochromePublic.aab) was used for Android N, O, and P, and
Trichrome (TrichromeChrome.aab + TrichromeLibrary.apk + TrichromeWebView.aab)
was used on Android Q+; both have been removed from the codebase.

 * Chrome (ChromePublic.aab / ChromePublic.apk) packages `libchrome.so`
   uncompressed within the apk, loaded by `libchromium_android_linker.so` using
   `android_dlopen_ext()` to enable RELRO sharing.
 * WebView (SystemWebView.aab / SystemWebView.apk) packages
   `libwebviewchromium.so` uncompressed within the apk, loaded by the system's
   WebView loading code, which handles RELRO sharing (see
   [WebView loading](../android_webview/docs/how-does-loading-work.md)).

## Build Variants
The packaging above extends to cover 32-bit, 64-bit-only, and 64-bit with
32-bit support device configurations.

Chrome ships as a single-ABI build (either 32-bit or 64-bit depending on the
device). `chrome_public_bundle` / `chrome_public_apk` contain a single
`libchrome.so` for the target ABI.

On 64-bit targets with a secondary ABI, `chrome_public_32_bundle` builds a
32-bit browser instead, but that target only exists for more convenient binary
size testing (so 32-bit and 64-bit impact can be measured with the same output
directory).

WebView must provide a library for every ABI that client apps on the device may
use: 32-bit only on 32-bit devices, 64-bit only on 64-bit-only devices, and both
32-bit and 64-bit libraries on 64-bit devices that also run 32-bit apps (32-bit
client apps use the 32-bit library, and vice-versa). On 64-bit targets,
`system_webview_64_32_apk` / `system_webview_64_32_bundle` package both a 32-bit
and a 64-bit `libwebviewchromium.so`, while `system_webview_64_*` and
`system_webview_32_*` package only one of them. See
[//android_webview/BUILD.gn](../android_webview/BUILD.gn).

## Crashpad Packaging
 * Crashpad is a native library providing out-of-process crash dumping. When a
   dump is requested (e.g. after a crash), a Crashpad handler process is started
   to produce a dump.
 * All of the Crashpad handler code is linked into the package's native
   library. `libcrashpad_handler_trampoline.so` is a minimal executable
   packaged with the main native library, stored uncompressed and left
   unextracted. When a dump is requested, `/system/bin/linker` is executed to
   load the trampoline from the APK, which in turn `dlopen()`s the main
   native library to load the remaining Crashpad handler code.

## Debug Information
**What is it?**
 * Sections of an ELF that provide debugging and symbolization information (e.g. ability convert addresses to function & line numbers).

**How we use it:**
 * ELF debug information is too big to push to devices, even for local development.
 * All of our APKs include `.so` files with debug information removed via `strip`.
 * Unstripped libraries are stored at `out/Default/lib.unstripped`.
   * Many of our scripts are hardcoded to look for them there.

## Unwind Info & Frame Pointers
**What are they:**
 * Unwind info is data that describes how to unwind the stack. It is:
   * It is required to support C++ exceptions (which Chrome doesn't use).
   * It can also be used to produce stack traces.
   * It is generally stored in an ELF section called `.eh_frame` & `.eh_frame_hdr`, but arm32 stores it in `.ARM.exidx` and `.ARM.extab`.
     * You can see these sections via: `readelf -S libchrome.so`
 * "Frame Pointers" is a calling convention that ensures every function call has the return address pushed onto the stack.
   * Frame Pointers can also be used to produce stack traces (but without entries for inlined functions).

**How we use them:**
 * We disable unwind information (search for [`exclude_unwind_tables`](https://cs.chromium.org/search/?q=exclude_unwind_tables+file:%5C.gn&type=cs)).
 * For all architectures except arm64, we disable frame pointers in order to reduce binary size (search for [`enable_frame_pointers`](https://cs.chromium.org/search/?q=enable_frame_pointers+file:%5C.gn&type=cs)).
 * Crashes are unwound offline using `minidump_stackwalk`, which can create a stack trace given a snapshot of stack memory and the unstripped library (see [//docs/testing/using_crashpad_with_content_shell.md](testing/using_crashpad_with_content_shell.md))
 * To facilitate heap profiling, we ship unwind information to arm32 canary & dev channels as a separate file: `assets/unwind_cfi_32`

## JNI Native Methods Resolution
 * `JNI_OnLoad()` and `Java_*` symbols are exported by linker script.
 * No manual JNI registration is done. Symbols are resolved lazily by the runtime.

## RELRO Sharing
**What is it?**
 * RELRO refers to the ELF segment `GNU_RELRO`. It contains data that the linker marks as read-only after it applies relocations.
   * To inspect the size of the segment: `readelf --segments libchrome.so`
   * For `libchrome.so` the region occupies about 3.1MiB on arm32 and 2.6MiB on arm64
 * If two processes map this segment to the same virtual address space, then pages of memory within the segment which contain only relative relocations (99% of them) will be byte-for-byte identical.
 * "RELRO sharing" is when this segment is moved into shared memory and shared by multiple processes.
 * Processes `fork()`ed from the app zygote (where the library is loaded) share RELRO (via `fork()`'s copy-on-write semantics), but this region is not shared with other process types (privileged, utility, GPU)

**How does it work?**
 * For a more detailed description, refer to comments in [Linker.java](https://cs.chromium.org/chromium/src/base/android/java/src/org/chromium/base/library_loader/Linker.java).
 * For WebView, the OS maintains a RELRO file on disk with the contents of the
   `GNU_RELRO` segment; apps using WebView load `libwebviewchromium.so` at the
   same virtual address and apply RELRO sharing against that memory-mapped file
   (see [WebView loading](../android_webview/docs/how-does-loading-work.md#loading-native-code-with-relro-sharing)).
 * Chrome uses `android_dlopen_ext()` and `ASharedMemory_create()` (or
   `memfd_create()` on Android 17+) to perform RELRO sharing, and then relies
   on a subsequent call to `System.loadLibrary()` to enable JNI method
   resolution without loading the library a second time.
 * For renderer processes, Chrome `fork()`s from a chrome-specific app zygote.
   `libchrome.so` is loaded in the zygote before `fork()`, providing
   copy-on-write memory semantics so RELRO sharing is redundant among renderers.
 * On Android Q-R, the Browser process creates the shared RELRO region and
   distributes it to non-zygote child processes (the App Zygote falls back to
   loading with the system linker).
 * On Android S+, the RELRO region is created in the App Zygote, picked up by
   the Browser process (via the first forked child), which then redistributes
   the region to all other processes. Receiving the region and remapping it on
   top of the non-shared RELRO happens asynchronously after the library has
   been loaded, while native code is generally already running, so the
   replacement must be atomic.

**Security properties:**
 * When the Browser process consumes a shared RELRO FD produced by the App
   Zygote, it relies on the App Zygote not hosting untrusted code or data. The
   initial forked child process transferring the `IRelroLibInfo` parcel during
   `ChildProcessService.setupConnection()` must be done before any untrusted web
   or network input is processed.
 * After populating the shared memory region, the producer unmaps its temporary
   writable mapping and marks the FD read-only.
 * For the broader App Zygote threat model and cross-process isolation
   invariants, see [Chrome Android Sandbox Design](security/android-sandbox.md#zygote).



## Library Prefetching
 * During start-up, we `fork()` a process that reads a byte from each page of the library's memory (or just the ordered range of the library).
   * See [//base/android/library_loader/](../base/android/library_loader/).

## Historical Tidbits
 * We used to use the system linker on M (`ModernLinker.java`).
   * This was removed due to [poor performance](https://bugs.chromium.org/p/chromium/issues/detail?id=719977).
 * We used to use `relocation_packer` to pack relocations after linking, which complicated our build system and caused many problems for our tools because it caused logical addresses to differ from physical addresses.
   * We now link with `lld`, which supports packed relocations natively and doesn't have these problems.
 * We used to use the Crazy Linker until Android M was deprecated
   * It allowed storing `libchrome.so` uncompressed within the apk before the
     system linker allowed it (with the name `crazy.libchrome.so` to avoid extraction).
   * It was loaded directly from the apk via `libchromium_android_linker.so`.
   * Only JNI_OnLoad was exported. Explicit JNI registration was required
     because the Android runtime uses the system's `dlsym()`, which doesn't know
     about Crazy-Linker-opened libraries. (see [JNI README](/third_party/jni_zero/README.md)).

## See Also
 * [//docs/android_build_instructions.md](android_build_instructions.md)
 * [//docs/native_relocations.md](native_relocations.md)
 * [//base/android/linker/BUILD.gn](../base/android/linker/BUILD.gn)
