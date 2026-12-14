#pragma once

#include <stddef.h>
#include <wchar.h>

#if defined(_WIN32)
    #define UGTAX_ERIC_CALL __cdecl
    #if defined(UGTAX_ERIC_ADAPTER_BUILD)
        #define UGTAX_ERIC_API __declspec(dllexport)
    #else
        #define UGTAX_ERIC_API __declspec(dllimport)
    #endif
#else
    #define UGTAX_ERIC_CALL
    #if defined(UGTAX_ERIC_ADAPTER_BUILD)
        #define UGTAX_ERIC_API __attribute__((visibility("default")))
    #else
        #define UGTAX_ERIC_API
    #endif
#endif

#ifdef __cplusplus
    #define UGTAX_ERIC_NOEXCEPT noexcept
extern "C" {
#else
    #define UGTAX_ERIC_NOEXCEPT
#endif

/*
 * Create and initialize an adapter instance.
 *
 * eric_dll_path is the full path to ericapi.dll.
 * log_path must name an existing writable directory.
 * On success, *out_adapter is an opaque context owned by the caller.
 * Any returned error string must be released with ugtax_eric_free_string.
 */
UGTAX_ERIC_API int UGTAX_ERIC_CALL ugtax_eric_create(
    const wchar_t* eric_dll_path,
    const wchar_t* log_path,
    void** out_adapter,
    char** out_error) UGTAX_ERIC_NOEXCEPT;

/*
 * Process an XBRL payload.
 *
 * send_to_finanzamt == 0: validate only; no certificate is required.
 * send_to_finanzamt == 1: validate and send; certificate and password required.
 *
 * The function returns an ERiC return code on an ERiC call, or a negative
 * UGTAX adapter error code if the adapter itself could not complete the call.
 * Output strings are UTF-8 allocations owned by the caller and must be freed
 * with ugtax_eric_free_string.
 */
UGTAX_ERIC_API int UGTAX_ERIC_CALL ugtax_eric_process(
    void* adapter,
    const char* xbrl_data,
    size_t xbrl_size,
    const char* datenart_version,
    int send_to_finanzamt,
    const wchar_t* certificate_path,
    const char* certificate_password,
    char** out_return_xml,
    char** out_server_xml,
    char** out_error) UGTAX_ERIC_NOEXCEPT;

UGTAX_ERIC_API int UGTAX_ERIC_CALL ugtax_eric_check_xml(
    void* adapter,
    const char* xml_data,
    size_t xml_size,
    const char* datenart_version,
    char** out_response_xml,
    char** out_error) UGTAX_ERIC_NOEXCEPT;

UGTAX_ERIC_API void UGTAX_ERIC_CALL ugtax_eric_free_string(char* value) UGTAX_ERIC_NOEXCEPT;
UGTAX_ERIC_API void UGTAX_ERIC_CALL ugtax_eric_destroy(void* adapter) UGTAX_ERIC_NOEXCEPT;

#ifdef __cplusplus
} /* extern "C" */
#endif
