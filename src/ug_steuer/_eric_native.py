"""ctypes binding for the small native ERiC adapter.

This module deliberately knows only the adapter's own C ABI. ERiC function
signatures and structs are compiled from the official ERiC SDK headers in C++.
"""

from __future__ import annotations

import ctypes
import os
from pathlib import Path


class NativeEricAdapterError(RuntimeError):
    """Raised when the native ERiC adapter cannot be loaded or used."""


class NativeEricAdapter:
    """Owns one initialized native ERiC adapter instance."""

    def __init__(self, eric_dll_path: str | Path, log_path: str | Path) -> None:
        self._dll = self._load_adapter_dll()
        self._context = ctypes.c_void_p()
        self._configure_functions()

        error = ctypes.c_void_p()
        result = self._dll.ugtax_eric_create(
            str(Path(eric_dll_path).resolve()),
            str(Path(log_path).resolve()),
            ctypes.byref(self._context),
            ctypes.byref(error),
        )
        message = self._consume_string(error)
        if result != 0:
            raise NativeEricAdapterError(
                message or f"Native ERiC adapter initialization failed ({result})."
            )
        if not self._context.value:
            raise NativeEricAdapterError(
                "Native ERiC adapter returned success without an instance handle."
            )

    @staticmethod
    def _load_adapter_dll() -> ctypes.CDLL:
        explicit_path = os.environ.get("UGTAX_ERIC_ADAPTER_PATH")
        if explicit_path:
            path = Path(explicit_path).expanduser().resolve()
            if not path.is_file():
                raise NativeEricAdapterError(
                    f"UGTAX_ERIC_ADAPTER_PATH does not point to a file: {path}"
                )
            try:
                return ctypes.CDLL(str(path))
            except OSError as exc:
                raise NativeEricAdapterError(
                    f"Could not load native ERiC adapter DLL {path}: {exc}"
                ) from exc

        repository_root = Path(__file__).resolve().parents[2]
        candidates = (
            repository_root / "build" / "eric-adapter" / "Release"
            / "ugtax_eric_adapter.dll",
            repository_root / "build" / "eric-adapter" / "Debug"
            / "ugtax_eric_adapter.dll",
            repository_root / "build" / "eric-adapter"
            / "ugtax_eric_adapter.dll",
        )
        for path in candidates:
            if path.is_file():
                try:
                    return ctypes.CDLL(str(path))
                except OSError as exc:
                    raise NativeEricAdapterError(
                        f"Could not load native ERiC adapter DLL {path}: {exc}"
                    ) from exc

        expected = candidates[0]
        raise NativeEricAdapterError(
            "The native ERiC adapter DLL was not found. Build it with:\n"
            "  cmake -S native/eric_adapter -B build/eric-adapter -A x64 "
            '-DERIC_SDK_ROOT="<path-to-Windows-x86_64-SDK>"\n'
            "  cmake --build build/eric-adapter --config Release\n"
            f"Expected output: {expected}\n"
            "Alternatively set UGTAX_ERIC_ADAPTER_PATH."
        )

    def _configure_functions(self) -> None:
        dll = self._dll
        dll.ugtax_eric_create.argtypes = [
            ctypes.c_wchar_p,
            ctypes.c_wchar_p,
            ctypes.POINTER(ctypes.c_void_p),
            ctypes.POINTER(ctypes.c_void_p),
        ]
        dll.ugtax_eric_create.restype = ctypes.c_int

        dll.ugtax_eric_process.argtypes = [
            ctypes.c_void_p,
            ctypes.c_char_p,
            ctypes.c_size_t,
            ctypes.c_char_p,
            ctypes.c_int,
            ctypes.c_wchar_p,
            ctypes.c_char_p,
            ctypes.POINTER(ctypes.c_void_p),
            ctypes.POINTER(ctypes.c_void_p),
            ctypes.POINTER(ctypes.c_void_p),
        ]
        dll.ugtax_eric_process.restype = ctypes.c_int

        dll.ugtax_eric_check_xml.argtypes = [
            ctypes.c_void_p,
            ctypes.c_char_p,
            ctypes.c_size_t,
            ctypes.c_char_p,
            ctypes.POINTER(ctypes.c_void_p),
            ctypes.POINTER(ctypes.c_void_p),
        ]
        dll.ugtax_eric_check_xml.restype = ctypes.c_int

        dll.ugtax_eric_free_string.argtypes = [ctypes.c_void_p]
        dll.ugtax_eric_free_string.restype = None
        dll.ugtax_eric_destroy.argtypes = [ctypes.c_void_p]
        dll.ugtax_eric_destroy.restype = None

    def _consume_string(self, pointer: ctypes.c_void_p) -> str:
        address = pointer.value
        if not address:
            return ""
        try:
            return ctypes.string_at(address).decode("utf-8", errors="replace")
        finally:
            self._dll.ugtax_eric_free_string(ctypes.c_void_p(address))

    def process(
        self,
        xbrl_data: bytes,
        datenart_version: str,
        *,
        send_to_finanzamt: bool = False,
        certificate_path: str | Path | None = None,
        certificate_password: str | None = None,
    ) -> tuple[int, str, str, str]:
        """Run ERiC and return code, return XML, server XML and error text."""
        return_xml = ctypes.c_void_p()
        server_xml = ctypes.c_void_p()
        error = ctypes.c_void_p()

        cert_path = (
            str(Path(certificate_path).resolve())
            if certificate_path is not None
            else None
        )
        password = (
            certificate_password.encode("utf-8")
            if certificate_password is not None
            else None
        )

        result = self._dll.ugtax_eric_process(
            self._context,
            xbrl_data,
            len(xbrl_data),
            datenart_version.encode("utf-8"),
            int(send_to_finanzamt),
            cert_path,
            password,
            ctypes.byref(return_xml),
            ctypes.byref(server_xml),
            ctypes.byref(error),
        )

        return_text = self._consume_string(return_xml)
        server_text = self._consume_string(server_xml)
        error_text = self._consume_string(error)

        if result < 0:
            raise NativeEricAdapterError(
                error_text or f"Native ERiC adapter failed ({result})."
            )
        return result, return_text, server_text, error_text

    def check_xml(
        self, xml_data: bytes, datenart_version: str
    ) -> tuple[int, str, str]:
        response_xml = ctypes.c_void_p()
        error = ctypes.c_void_p()

        result = self._dll.ugtax_eric_check_xml(
            self._context,
            xml_data,
            len(xml_data),
            datenart_version.encode("utf-8"),
            ctypes.byref(response_xml),
            ctypes.byref(error),
        )
        response_text = self._consume_string(response_xml)
        error_text = self._consume_string(error)

        if result < 0:
            raise NativeEricAdapterError(
                error_text or f"Native ERiC adapter failed ({result})."
            )
        return result, response_text, error_text

    def close(self) -> None:
        if self._context.value:
            self._dll.ugtax_eric_destroy(self._context)
            self._context = ctypes.c_void_p()

    def __enter__(self) -> NativeEricAdapter:
        return self

    def __exit__(self, *_: object) -> None:
        self.close()
