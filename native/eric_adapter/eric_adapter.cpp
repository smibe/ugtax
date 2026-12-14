#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <ericapi.h>
#include "ugtax_eric_adapter.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace {

constexpr int kAdapterInvalidArgument = -10001;
constexpr int kAdapterLoadLibraryFailed = -10002;
constexpr int kAdapterMissingSymbol = -10003;
constexpr int kAdapterInitializationFailed = -10004;
constexpr int kAdapterInternalError = -10005;
constexpr int kAdapterOutOfMemory = -10006;

std::string wide_to_utf8(const std::wstring& value) {
    if (value.empty()) {
        return {};
    }

    const int required = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (required <= 0) {
        throw std::runtime_error("Could not convert a Windows path to UTF-8.");
    }

    std::string result(static_cast<std::size_t>(required), '\0');
    const int written = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), result.data(), required,
        nullptr, nullptr);
    if (written != required) {
        throw std::runtime_error("Could not convert a Windows path to UTF-8.");
    }
    return result;
}

std::string win32_error_message(DWORD error) {
    wchar_t* message = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, error, 0, reinterpret_cast<LPWSTR>(&message), 0, nullptr);

    std::string result;
    if (length != 0 && message != nullptr) {
        result = wide_to_utf8(std::wstring(message, length));
        LocalFree(message);
    } else {
        result = "Windows error " + std::to_string(error);
    }
    return result;
}

char* duplicate_string(std::string_view value) noexcept {
    auto* memory = static_cast<char*>(std::malloc(value.size() + 1));
    if (memory == nullptr) {
        return nullptr;
    }
    if (!value.empty()) {
        std::memcpy(memory, value.data(), value.size());
    }
    memory[value.size()] = '\0';
    return memory;
}

void set_error(char** out_error, std::string_view message) noexcept {
    if (out_error == nullptr) {
        return;
    }
    *out_error = duplicate_string(message);
}

template <typename Function>
Function load_function(HMODULE module, const char* name) {
    const auto address = GetProcAddress(module, name);
    if (address == nullptr) {
        throw std::runtime_error(
            std::string("ERiC export not found: ") + name);
    }
    // Function is decltype(&the_function_from_ericapi_h), so the compiler
    // supplies the exact parameter types and calling convention from the SDK.
    return reinterpret_cast<Function>(address);
}

static_assert(sizeof(EricZertifikatHandle) == sizeof(std::uint32_t),
    "Unexpected ERiC certificate handle size.");

struct EricApi {
    HMODULE module = nullptr;

    decltype(&EricInitialisiere) initialize = nullptr;
    decltype(&EricBeende) finalize = nullptr;
    decltype(&EricBearbeiteVorgang) process = nullptr;
    decltype(&EricCheckXML) check_xml = nullptr;
    decltype(&EricGetHandleToCertificate) get_certificate = nullptr;
    decltype(&EricCloseHandleToCertificate) close_certificate = nullptr;
    decltype(&EricHoleFehlerText) get_error_text = nullptr;
    decltype(&EricRueckgabepufferErzeugen) create_buffer = nullptr;
    decltype(&EricRueckgabepufferInhalt) buffer_content = nullptr;
    decltype(&EricRueckgabepufferFreigeben) free_buffer = nullptr;

    bool initialized = false;
    bool owns_initialization = false;
};

struct UgtaxEricAdapter {
    EricApi api;
    std::mutex mutex;
};

struct BufferGuard {
    EricApi* api = nullptr;
    EricRueckgabepufferHandle handle = nullptr;

    explicit BufferGuard(EricApi& value)
        : api(&value), handle(value.create_buffer()) {}

    ~BufferGuard() {
        if (api != nullptr && handle != nullptr) {
            api->free_buffer(handle);
        }
    }

    BufferGuard(const BufferGuard&) = delete;
    BufferGuard& operator=(const BufferGuard&) = delete;
};

struct CertificateGuard {
    EricApi* api = nullptr;
    EricZertifikatHandle handle = 0;
    bool opened = false;

    ~CertificateGuard() {
        if (opened && api != nullptr) {
            api->close_certificate(handle);
        }
    }

    CertificateGuard(const CertificateGuard&) = delete;
    CertificateGuard& operator=(const CertificateGuard&) = delete;
};

std::string read_buffer(EricApi& api, EricRueckgabepufferHandle handle) {
    const char* content = api.buffer_content(handle);
    return content == nullptr ? std::string{} : std::string(content);
}

std::string error_text(EricApi& api, int error_code) {
    BufferGuard buffer(api);
    if (buffer.handle == nullptr) {
        return "ERiC error code " + std::to_string(error_code);
    }

    const int result = api.get_error_text(error_code, buffer.handle);
    const std::string message = read_buffer(api, buffer.handle);
    if (result != 0 || message.empty()) {
        return "ERiC error code " + std::to_string(error_code);
    }
    return message;
}

void copy_outputs(
    const std::string& return_xml,
    const std::string& server_xml,
    char** out_return_xml,
    char** out_server_xml) {
    if (out_return_xml != nullptr) {
        *out_return_xml = duplicate_string(return_xml);
        if (*out_return_xml == nullptr) {
            throw std::bad_alloc();
        }
    }
    if (out_server_xml != nullptr) {
        *out_server_xml = duplicate_string(server_xml);
        if (*out_server_xml == nullptr) {
            if (out_return_xml != nullptr) {
                std::free(*out_return_xml);
                *out_return_xml = nullptr;
            }
            throw std::bad_alloc();
        }
    }
}

void clear_outputs(
    char** out_return_xml,
    char** out_server_xml,
    char** out_error) noexcept {
    if (out_return_xml != nullptr) {
        *out_return_xml = nullptr;
    }
    if (out_server_xml != nullptr) {
        *out_server_xml = nullptr;
    }
    if (out_error != nullptr) {
        *out_error = nullptr;
    }
}

} // namespace

extern "C" __declspec(dllexport) int __cdecl ugtax_eric_create(
    const wchar_t* eric_dll_path,
    const wchar_t* log_path,
    void** out_adapter,
    char** out_error) noexcept {
    if (out_adapter != nullptr) {
        *out_adapter = nullptr;
    }
    if (out_error != nullptr) {
        *out_error = nullptr;
    }
    if (eric_dll_path == nullptr || log_path == nullptr ||
        out_adapter == nullptr) {
        set_error(out_error, "Invalid argument to ugtax_eric_create.");
        return kAdapterInvalidArgument;
    }

    auto adapter = std::unique_ptr<UgtaxEricAdapter>(
        new (std::nothrow) UgtaxEricAdapter());
    if (!adapter) {
        set_error(out_error, "Not enough memory to create the ERiC adapter.");
        return kAdapterOutOfMemory;
    }

    try {
        const std::filesystem::path dll_path =
            std::filesystem::absolute(std::filesystem::path(eric_dll_path));
        const std::filesystem::path plugin_path = dll_path.parent_path();
        const std::filesystem::path log_directory(log_path);

        adapter->api.module = LoadLibraryExW(
            dll_path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (adapter->api.module == nullptr) {
            set_error(out_error, win32_error_message(GetLastError()));
            return kAdapterLoadLibraryFailed;
        }

        auto& api = adapter->api;
        api.initialize = load_function<decltype(api.initialize)>(
            api.module, "EricInitialisiere");
        api.finalize = load_function<decltype(api.finalize)>(
            api.module, "EricBeende");
        api.process = load_function<decltype(api.process)>(
            api.module, "EricBearbeiteVorgang");
        api.check_xml = load_function<decltype(api.check_xml)>(
            api.module, "EricCheckXML");
        api.get_certificate = load_function<decltype(api.get_certificate)>(
            api.module, "EricGetHandleToCertificate");
        api.close_certificate = load_function<decltype(api.close_certificate)>(
            api.module, "EricCloseHandleToCertificate");
        api.get_error_text = load_function<decltype(api.get_error_text)>(
            api.module, "EricHoleFehlerText");
        api.create_buffer = load_function<decltype(api.create_buffer)>(
            api.module, "EricRueckgabepufferErzeugen");
        api.buffer_content = load_function<decltype(api.buffer_content)>(
            api.module, "EricRueckgabepufferInhalt");
        api.free_buffer = load_function<decltype(api.free_buffer)>(
            api.module, "EricRueckgabepufferFreigeben");

        const std::string plugin_path_utf8 = wide_to_utf8(plugin_path.wstring());
        const std::string log_path_utf8 = wide_to_utf8(log_directory.wstring());

        const int init_result = api.initialize(
            plugin_path_utf8.c_str(), log_path_utf8.c_str());
        // ERiC returns 4 when it is already initialized. The existing Python
        // wrapper treats that as usable too; keep that behavior for now.
        if (init_result != 0 && init_result != 4) {
            set_error(out_error,
                "EricInitialisiere failed with code " +
                    std::to_string(init_result));
            FreeLibrary(api.module);
            api.module = nullptr;
            return kAdapterInitializationFailed;
        }

        api.initialized = true;
        api.owns_initialization = (init_result == 0);
        *out_adapter = adapter.release();
        return 0;
    } catch (const std::exception& exception) {
        set_error(out_error, exception.what());
        if (adapter->api.module != nullptr) {
            FreeLibrary(adapter->api.module);
            adapter->api.module = nullptr;
        }
        return kAdapterMissingSymbol;
    } catch (...) {
        set_error(out_error, "Unknown error while creating the ERiC adapter.");
        if (adapter->api.module != nullptr) {
            FreeLibrary(adapter->api.module);
            adapter->api.module = nullptr;
        }
        return kAdapterInternalError;
    }
}

extern "C" __declspec(dllexport) int __cdecl ugtax_eric_process(
    void* opaque_adapter,
    const char* xbrl_data,
    std::size_t xbrl_size,
    const char* datenart_version,
    int send_to_finanzamt,
    const wchar_t* certificate_path,
    const char* certificate_password,
    char** out_return_xml,
    char** out_server_xml,
    char** out_error) noexcept {
    clear_outputs(out_return_xml, out_server_xml, out_error);

    if (opaque_adapter == nullptr || xbrl_data == nullptr ||
        datenart_version == nullptr ||
        (send_to_finanzamt != 0 && send_to_finanzamt != 1) ||
        (send_to_finanzamt != 0 &&
            (certificate_path == nullptr || certificate_password == nullptr))) {
        set_error(out_error, "Invalid argument to ugtax_eric_process.");
        return kAdapterInvalidArgument;
    }

    auto& adapter = *static_cast<UgtaxEricAdapter*>(opaque_adapter);
    std::lock_guard<std::mutex> lock(adapter.mutex);
    auto& api = adapter.api;

    try {
        BufferGuard return_buffer(api);
        BufferGuard server_buffer(api);
        if (return_buffer.handle == nullptr || server_buffer.handle == nullptr) {
            set_error(out_error, "ERiC could not allocate a return buffer.");
            return kAdapterInternalError;
        }

        std::string xbrl(xbrl_data, xbrl_size);
        const std::string datenart(datenart_version);
        std::string password;
        CertificateGuard certificate;
        certificate.api = &api;

        eric_verschluesselungs_parameter_t crypto{};
        const eric_verschluesselungs_parameter_t* crypto_parameter = nullptr;
        uint32_t flags = ERIC_VALIDIERE;

        if (send_to_finanzamt != 0) {
            const std::string cert_path_utf8 =
                wide_to_utf8(std::wstring(certificate_path));
            uint32_t pin_support = 0;

            const int open_result = api.get_certificate(
                &certificate.handle, &pin_support,
                reinterpret_cast<const byteChar*>(cert_path_utf8.c_str()));
            if (open_result != 0) {
                set_error(out_error, error_text(api, open_result));
                return open_result;
            }
            certificate.opened = true;

            password.assign(certificate_password);
            crypto.version = 3;
            crypto.zertifikatHandle = certificate.handle;
            crypto.pin = reinterpret_cast<const byteChar*>(password.c_str());
            crypto_parameter = &crypto;
            flags = ERIC_VALIDIERE | ERIC_SENDE;
        }

        const int result = api.process(
            xbrl.c_str(),
            datenart.c_str(),
            flags,
            nullptr,
            crypto_parameter,
            return_buffer.handle,
            server_buffer.handle);

        const std::string return_xml =
            read_buffer(api, return_buffer.handle);
        const std::string server_xml =
            read_buffer(api, server_buffer.handle);
        copy_outputs(return_xml, server_xml, out_return_xml, out_server_xml);

        if (result != 0) {
            set_error(out_error, error_text(api, result));
        }
        return result;
    } catch (const std::bad_alloc&) {
        set_error(out_error, "Not enough memory while processing the ERiC result.");
        return kAdapterOutOfMemory;
    } catch (const std::exception& exception) {
        set_error(out_error, exception.what());
        return kAdapterInternalError;
    } catch (...) {
        set_error(out_error, "Unknown error while processing the ERiC request.");
        return kAdapterInternalError;
    }
}

extern "C" __declspec(dllexport) int __cdecl ugtax_eric_check_xml(
    void* opaque_adapter,
    const char* xml_data,
    std::size_t xml_size,
    const char* datenart_version,
    char** out_response_xml,
    char** out_error) noexcept {
    if (out_response_xml != nullptr) {
        *out_response_xml = nullptr;
    }
    if (out_error != nullptr) {
        *out_error = nullptr;
    }

    if (opaque_adapter == nullptr || xml_data == nullptr ||
        datenart_version == nullptr || out_response_xml == nullptr) {
        set_error(out_error, "Invalid argument to ugtax_eric_check_xml.");
        return kAdapterInvalidArgument;
    }

    auto& adapter = *static_cast<UgtaxEricAdapter*>(opaque_adapter);
    std::lock_guard<std::mutex> lock(adapter.mutex);
    auto& api = adapter.api;

    try {
        BufferGuard response_buffer(api);
        if (response_buffer.handle == nullptr) {
            set_error(out_error, "ERiC could not allocate a return buffer.");
            return kAdapterInternalError;
        }

        const std::string xml(xml_data, xml_size);
        const std::string datenart(datenart_version);
        const int result = api.check_xml(
            xml.c_str(), datenart.c_str(), response_buffer.handle);
        const std::string response = read_buffer(api, response_buffer.handle);
        *out_response_xml = duplicate_string(response);
        if (*out_response_xml == nullptr) {
            set_error(out_error, "Not enough memory for the ERiC response.");
            return kAdapterOutOfMemory;
        }

        if (result != 0) {
            set_error(out_error, error_text(api, result));
        }
        return result;
    } catch (const std::bad_alloc&) {
        set_error(out_error, "Not enough memory while processing the ERiC result.");
        return kAdapterOutOfMemory;
    } catch (const std::exception& exception) {
        set_error(out_error, exception.what());
        return kAdapterInternalError;
    } catch (...) {
        set_error(out_error, "Unknown error while checking the XML.");
        return kAdapterInternalError;
    }
}

extern "C" __declspec(dllexport) void __cdecl ugtax_eric_free_string(
    char* value) noexcept {
    std::free(value);
}

extern "C" __declspec(dllexport) void __cdecl ugtax_eric_destroy(
    void* opaque_adapter) noexcept {
    if (opaque_adapter == nullptr) {
        return;
    }

    std::unique_ptr<UgtaxEricAdapter> adapter(
        static_cast<UgtaxEricAdapter*>(opaque_adapter));
    {
        std::lock_guard<std::mutex> lock(adapter->mutex);
        if (adapter->api.initialized && adapter->api.owns_initialization) {
            adapter->api.finalize();
        }
        adapter->api.initialized = false;
        adapter->api.owns_initialization = false;
        if (adapter->api.module != nullptr) {
            FreeLibrary(adapter->api.module);
            adapter->api.module = nullptr;
        }
    }
}
