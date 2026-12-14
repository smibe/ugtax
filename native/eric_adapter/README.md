# Native ERiC adapter (Windows x64)

This small DLL is the native boundary between ugsteuer (Python) and the
official ERiC C API.

The adapter includes ericapi.h from the locally installed ERiC SDK. Function
pointer types are derived with decltype(&EricFunction) from those declarations;
the functions are resolved from ericapi.dll at runtime with GetProcAddress.
ERiC structures, handles, flags, argument lists, return types and calling
conventions therefore come from the SDK headers rather than duplicated Python
ctypes declarations.

The adapter intentionally exports a small, stable C ABI:

- ugtax_eric_create loads the selected ericapi.dll and initializes ERiC.
- ugtax_eric_process validates an XBRL payload, or validates and sends it
  using a certificate.
- ugtax_eric_check_xml calls EricCheckXML.
- ugtax_eric_free_string releases result strings allocated by the adapter.
- ugtax_eric_destroy finalizes ERiC and releases the DLL.

The exported functions use __cdecl so they can be called consistently from
Python via ctypes.CDLL. Calls into ERiC use the calling convention and exact
types declared in the SDK header.

## Build with Visual Studio / CMake

Use a Visual Studio Developer PowerShell or a terminal where the x64 MSVC
compiler and CMake are on PATH.

For the extracted SDK layout used during development, ERIC_SDK_ROOT must
point to the Windows-x86_64 directory (the directory containing include):

    cmake -S native/eric_adapter -B build/eric-adapter -A x64 -DERIC_SDK_ROOT="C:\path\to\ERiC-45.2.6.0\Windows-x86_64"
    cmake --build build/eric-adapter --config Release

The resulting DLL is normally:

    build/eric-adapter/Release/ugtax_eric_adapter.dll

The Windows EricWrapper loads this location automatically. To use a different
location, set UGTAX_ERIC_ADAPTER_PATH to the full DLL path.

No ERiC import library is needed: the adapter loads ericapi.dll at runtime.
Pass the full path to ericapi.dll to ugtax_eric_create. The adapter uses
that DLL's directory as the ERiC plugin directory, matching the layout expected
by the current ugsteuer wrapper.

## ABI and safety notes

- Build x64 only, matching the installed ERiC x86_64 SDK.
- Do not copy ERiC DLLs or plugins into this repository; they are licensed
  separately and must remain in the local SDK installation.
- The certificate password is used only for the duration of a send operation.
  It is not retained by the adapter.
- Each adapter instance serializes calls with a mutex. Do not destroy an
  instance while another thread is using it.
- On Windows, EricWrapper calls this adapter instead of binding to ERiC
  directly through ctypes.
- The adapter and Python integration are source-complete but still require a
  local MSVC build and runtime validation against the installed SDK before
  being treated as verified.
