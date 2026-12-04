#include "../include/WebView2Viewer.h"
#include "../include/BiDiEngine.h"
#include "../include/NppLog.h"
#include "../include/LinkPolicy.h"
#include "../include/ReaderText.h"
#include "../include/Config.h"
#include "../include/HtmlExporter.h"
#include "KelkBundle.inc"
#include "ReaderThemes.inc"
#include <initguid.h>
#include <WebView2.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <sstream>
#include <atomic>
#include <algorithm>
#include <optional>
#include <utility>
#include <limits>
#include <array>
#include <climits>

namespace {

void MatchSystemDpi(HWND parent, ICoreWebView2* view, ICoreWebView2Controller* controller) {
    const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    static const auto getContext = reinterpret_cast<HANDLE (WINAPI*)(HWND)>(GetProcAddress(user32, "GetWindowDpiAwarenessContext"));
    static const auto sameContext = reinterpret_cast<BOOL (WINAPI*)(HANDLE, HANDLE)>(GetProcAddress(user32, "AreDpiAwarenessContextsEqual"));
    static const auto windowDpi = reinterpret_cast<UINT (WINAPI*)(HWND)>(GetProcAddress(user32, "GetDpiForWindow"));
    static const auto processDpi = reinterpret_cast<UINT (WINAPI*)(HANDLE)>(GetProcAddress(user32, "GetSystemDpiForProcess"));
    if (!getContext || !sameContext || !windowDpi || !processDpi ||
        !sameContext(getContext(parent), DPI_AWARENESS_CONTEXT_SYSTEM_AWARE)) return;

    UINT32 pid = 0;
    if (FAILED(view->get_BrowserProcessId(&pid)) || !pid) return;
    HANDLE browser = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!browser) return;
    const UINT browserDpi = processDpi(browser);
    CloseHandle(browser);
    const UINT hostDpi = windowDpi(parent);
    if (!hostDpi || !browserDpi || browserDpi == hostDpi) return;

    // A browser started after a scale change can have a different system DPI from the still-running host.
    ICoreWebView2Controller3* dpiController = nullptr;
    if (FAILED(controller->QueryInterface(IID_ICoreWebView2Controller3, reinterpret_cast<void**>(&dpiController)))) return;
    if (SUCCEEDED(dpiController->put_ShouldDetectMonitorScaleChanges(FALSE))) {
        if (FAILED(dpiController->put_RasterizationScale(hostDpi / 96.0)))
            dpiController->put_ShouldDetectMonitorScaleChanges(TRUE);
        else
            NppLog("WebView2 rasterization matched to panel DPI %u (browser DPI %u)", hostDpi, browserDpi);
    }
    dpiController->Release();
}

bool ParseCheckboxRequest(const std::wstring& value, CheckboxRequest& request) {
    std::array<ULONGLONG, 5> fields = {};
    size_t offset = 0;
    for (size_t index = 0; index < fields.size(); ++index) {
        size_t end = value.find(L':', offset);
        if ((index + 1 == fields.size()) != (end == std::wstring::npos)) return false;
        if (end == std::wstring::npos) end = value.size();
        if (end == offset) return false;
        for (size_t i = offset; i < end; ++i) {
            if (value[i] < L'0' || value[i] > L'9') return false;
            unsigned digit = value[i] - L'0';
            if (fields[index] > ((std::numeric_limits<ULONGLONG>::max)() - digit) / 10) return false;
            fields[index] = fields[index] * 10 + digit;
        }
        if (index == 0) request.bufferId = value.substr(offset, end - offset);
        offset = end + 1;
    }
    if (!fields[0] || !fields[1] || fields[2] > INT_MAX || fields[3] > INT_MAX || fields[4] > 2) return false;
    request.renderRevision = fields[1];
    request.line = static_cast<int>(fields[2]);
    request.markerColumn = static_cast<int>(fields[3]);
    request.expectedState = fields[4] == 0 ? ' ' : fields[4] == 1 ? 'x' : 'X';
    return true;
}

template <class T> void ReleaseCom(T*& pointer) { if (pointer) { pointer->Release(); pointer = nullptr; } }

class EnvironmentCompletedHandler : public ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler {
    LONG m_ref = 1;
    std::function<HRESULT(HRESULT, ICoreWebView2Environment*)> m_func;
public:
    EnvironmentCompletedHandler(std::function<HRESULT(HRESULT, ICoreWebView2Environment*)> func) : m_func(func) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler) {
            *ppvObject = static_cast<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG ref = InterlockedDecrement(&m_ref);
        if (ref == 0) delete this;
        return ref;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT result, ICoreWebView2Environment* env) override {
        return m_func ? m_func(result, env) : S_OK;
    }
};

class ControllerCompletedHandler : public ICoreWebView2CreateCoreWebView2ControllerCompletedHandler {
    LONG m_ref = 1;
    std::function<HRESULT(HRESULT, ICoreWebView2Controller*)> m_func;
public:
    ControllerCompletedHandler(std::function<HRESULT(HRESULT, ICoreWebView2Controller*)> func) : m_func(func) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler) {
            *ppvObject = static_cast<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG ref = InterlockedDecrement(&m_ref);
        if (ref == 0) delete this;
        return ref;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT result, ICoreWebView2Controller* controller) override {
        return m_func ? m_func(result, controller) : S_OK;
    }
};

class WebMessageReceivedHandler : public ICoreWebView2WebMessageReceivedEventHandler {
    LONG m_ref = 1;
    std::function<HRESULT(ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs*)> m_func;
public:
    WebMessageReceivedHandler(std::function<HRESULT(ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs*)> func) : m_func(func) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_ICoreWebView2WebMessageReceivedEventHandler) {
            *ppvObject = static_cast<ICoreWebView2WebMessageReceivedEventHandler*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG ref = InterlockedDecrement(&m_ref);
        if (ref == 0) delete this;
        return ref;
    }
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, ICoreWebView2WebMessageReceivedEventArgs* args) override {
        return m_func ? m_func(sender, args) : S_OK;
    }
};

class NavigationStartingHandler : public ICoreWebView2NavigationStartingEventHandler {
    LONG m_ref = 1;
    std::function<HRESULT(ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs*)> m_func;
public:
    NavigationStartingHandler(std::function<HRESULT(ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs*)> func) : m_func(func) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_ICoreWebView2NavigationStartingEventHandler) {
            *ppvObject = static_cast<ICoreWebView2NavigationStartingEventHandler*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG ref = InterlockedDecrement(&m_ref);
        if (ref == 0) delete this;
        return ref;
    }
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, ICoreWebView2NavigationStartingEventArgs* args) override {
        return m_func ? m_func(sender, args) : S_OK;
    }
};

class ZoomFactorChangedHandler : public ICoreWebView2ZoomFactorChangedEventHandler {
    LONG m_ref = 1;
    std::function<HRESULT(ICoreWebView2Controller*, IUnknown*)> m_func;
public:
    ZoomFactorChangedHandler(std::function<HRESULT(ICoreWebView2Controller*, IUnknown*)> func) : m_func(func) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_ICoreWebView2ZoomFactorChangedEventHandler) {
            *ppvObject = static_cast<ICoreWebView2ZoomFactorChangedEventHandler*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG ref = InterlockedDecrement(&m_ref);
        if (ref == 0) delete this;
        return ref;
    }
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2Controller* sender, IUnknown* args) override {
        return m_func ? m_func(sender, args) : S_OK;
    }
};

class AcceleratorKeyPressedHandler : public ICoreWebView2AcceleratorKeyPressedEventHandler {
    LONG m_ref = 1;
    std::function<HRESULT(ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs*)> m_func;
public:
    explicit AcceleratorKeyPressedHandler(std::function<HRESULT(ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs*)> func) : m_func(std::move(func)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (riid != IID_IUnknown && riid != IID_ICoreWebView2AcceleratorKeyPressedEventHandler) return E_NOINTERFACE;
        *object = static_cast<ICoreWebView2AcceleratorKeyPressedEventHandler*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG ref = InterlockedDecrement(&m_ref); if (!ref) delete this; return ref; }
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2Controller* sender, ICoreWebView2AcceleratorKeyPressedEventArgs* args) override {
        return m_func ? m_func(sender, args) : S_OK;
    }
};

class ProcessFailedHandler : public ICoreWebView2ProcessFailedEventHandler {
    LONG m_ref = 1;
    std::function<HRESULT(ICoreWebView2ProcessFailedEventArgs*)> m_func;
public:
    explicit ProcessFailedHandler(std::function<HRESULT(ICoreWebView2ProcessFailedEventArgs*)> func) : m_func(std::move(func)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (riid != IID_IUnknown && riid != IID_ICoreWebView2ProcessFailedEventHandler) return E_NOINTERFACE;
        *object = static_cast<ICoreWebView2ProcessFailedEventHandler*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG ref = InterlockedDecrement(&m_ref); if (!ref) delete this; return ref; }
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args) override { return m_func(args); }
};

class NavigationCompletedHandler : public ICoreWebView2NavigationCompletedEventHandler {
    LONG m_ref = 1;
    std::function<HRESULT(ICoreWebView2NavigationCompletedEventArgs*)> m_func;
public:
    explicit NavigationCompletedHandler(std::function<HRESULT(ICoreWebView2NavigationCompletedEventArgs*)> func) : m_func(std::move(func)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (riid != IID_IUnknown && riid != IID_ICoreWebView2NavigationCompletedEventHandler) return E_NOINTERFACE;
        *object = static_cast<ICoreWebView2NavigationCompletedEventHandler*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG ref = InterlockedDecrement(&m_ref); if (!ref) delete this; return ref; }
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) override { return m_func(args); }
};

class WebResourceRequestedHandler : public ICoreWebView2WebResourceRequestedEventHandler {
    LONG m_ref = 1;
    std::function<HRESULT(ICoreWebView2WebResourceRequestedEventArgs*)> m_func;
public:
    explicit WebResourceRequestedHandler(std::function<HRESULT(ICoreWebView2WebResourceRequestedEventArgs*)> func) : m_func(std::move(func)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (riid != IID_IUnknown && riid != IID_ICoreWebView2WebResourceRequestedEventHandler) return E_NOINTERFACE;
        *object = static_cast<ICoreWebView2WebResourceRequestedEventHandler*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG ref = InterlockedDecrement(&m_ref); if (!ref) delete this; return ref; }
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) override { return m_func(args); }
};

std::wstring EscapeJsonString(const std::wstring& wide) {
    if (wide.empty()) return L"";
    std::wstringstream ss;
    for (wchar_t ch : wide) {
        switch (ch) {
            case L'\\': ss << L"\\\\"; break;
            case L'\"': ss << L"\\\""; break;
            case L'\b': ss << L"\\b"; break;
            case L'\f': ss << L"\\f"; break;
            case L'\n': ss << L"\\n"; break;
            case L'\r': ss << L"\\r"; break;
            case L'\t': ss << L"\\t"; break;
            default:
                if (ch < 0x20) {
                    wchar_t buf[7];
                    swprintf_s(buf, L"\\u%04x", (unsigned int)ch);
                    ss << buf;
                } else {
                    ss << ch;
                }
                break;
        }
    }
    return ss.str();
}

std::wstring EscapeJsonString(const std::string& utf8Str) {
    if (utf8Str.empty()) return L"";
    return EscapeJsonString(BiDiEngine::Utf8ToWide(utf8Str));
}

typedef HRESULT (STDAPICALLTYPE *CreateCoreWebView2EnvironmentWithOptionsFn)(
    PCWSTR browserExecutableFolder,
    PCWSTR userDataFolder,
    ICoreWebView2EnvironmentOptions* environmentOptions,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* environment_created_handler
);

std::wstring GetModuleDir() {
    wchar_t path[MAX_PATH] = { 0 };
    HMODULE hMod = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)&GetModuleDir, &hMod);
    GetModuleFileNameW(hMod, path, MAX_PATH);
    PathRemoveFileSpecW(path);
    return path;
}

} // namespace

WebView2Viewer::WebView2Viewer() = default;

// One picture request: the file is read on a thread-pool worker (a slow disk or share must not stall Notepad++), and
// the response is made back on the UI thread, which owns every WebView2 object.
struct WebView2Viewer::ImageRequest {
    ICoreWebView2WebResourceRequestedEventArgs* args = nullptr;
    ICoreWebView2Deferral* deferral = nullptr;
    HWND window = nullptr;
    LPARAM id = 0;                 // unique for the process: the posted message names the request by it
    std::wstring folder;
    std::string urlPath;
    std::optional<HtmlExporter::DocumentImage> image; // written by the worker before it sets ready
    std::atomic<bool> ready{false};
};

namespace {
constexpr const wchar_t* kPictureWindowClass = L"NppMarkdownNextPictureReads";
std::atomic<LPARAM> g_nextPictureId{1};

// A message no other window in Notepad++ knows, so a post that reaches a recycled window handle does nothing there.
UINT PictureReadMessage() {
    static const UINT message = RegisterWindowMessageW(L"NppMarkdownNextPictureRead");
    return message;
}

HMODULE PluginModule() {
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&PictureReadMessage), &module);
    return module;
}
}

WebView2Viewer::~WebView2Viewer() {
    if (m_lifetime) m_lifetime->active = false;
    if (!g_isDllDetaching) Close();
}

bool WebView2Viewer::IsAvailable() {
    std::wstring modDir = GetModuleDir();
    std::wstring loaderPath = modDir + L"\\WebView2Loader.dll";
    if (PathFileExistsW(loaderPath.c_str())) return true;
    if (PathFileExistsW(L"WebView2Loader.dll")) return true;
    return false;
}

void WebView2Viewer::Close() {
    if (m_lifetime) m_lifetime->active = false;
    m_lifetime.reset();
    m_pendingRender = {};
    m_renderedBufferId.clear();
    m_documentFolder.clear(); // a new viewer gets it with its first render
    m_imagesServed = false;
    for (const auto& job : m_imageRequests) { // reads still running: their requests end with the closed webview
        if (job->deferral) job->deferral->Complete();
        ReleaseCom(job->deferral);
        ReleaseCom(job->args);
    }
    m_imageRequests.clear();
    if (m_imageWindow) {
        DestroyWindow(m_imageWindow);
        m_imageWindow = nullptr;
        UnregisterClassW(kPictureWindowClass, PluginModule()); // its procedure must not outlive the plugin DLL
    }
    ++m_renderSequence;
    if (m_pWebView) {
        m_pWebView->Release();
        m_pWebView = nullptr;
    }
    if (m_pController) {
        m_pController->Close();
        m_pController->Release();
        m_pController = nullptr;
    }
    if (m_pEnvironment) {
        m_pEnvironment->Release();
        m_pEnvironment = nullptr;
    }
    if (m_hLoaderModule) {
        FreeLibrary(m_hLoaderModule);
        m_hLoaderModule = nullptr;
    }
    m_isInitialized = false;
    m_isInitializing = false;
    m_pageReady = false;
}

bool WebView2Viewer::Initialize(HWND hParentWnd, const std::wstring& userDataDir) {
    if (m_isInitialized || m_isInitializing) return true;
    m_hParent = hParentWnd;
    m_isInitializing = true;
    m_pageReady = false;
    m_lifetime = std::make_shared<ViewerLifetime>();

    std::wstring modDir = GetModuleDir();
    std::wstring loaderPath = modDir + L"\\WebView2Loader.dll";
    m_hLoaderModule = LoadLibraryW(loaderPath.c_str());
    if (!m_hLoaderModule) {
        m_hLoaderModule = LoadLibraryW(L"WebView2Loader.dll");
    }
    if (!m_hLoaderModule) {
        NppLog("WebView2 Initialize: WebView2Loader.dll not found (tried %ls)", loaderPath.c_str());
        m_isInitializing = false;
        NotifyInitFailed();
        return false;
    }

    auto pfnCreate = (CreateCoreWebView2EnvironmentWithOptionsFn)GetProcAddress(
        m_hLoaderModule, "CreateCoreWebView2EnvironmentWithOptions"
    );
    if (!pfnCreate) {
        NppLog("WebView2 Initialize: CreateCoreWebView2EnvironmentWithOptions export missing");
        m_isInitializing = false;
        NotifyInitFailed();
        return false;
    }

    // Prepare user data directory in %TEMP%\NppMarkdownNext_WebView2
    std::wstring targetUserData = userDataDir;
    if (targetUserData.empty()) {
        wchar_t tempPath[MAX_PATH] = { 0 };
        GetTempPathW(MAX_PATH, tempPath);
        targetUserData = std::wstring(tempPath) + L"NppMarkdownNext_WebView2";
    }
    CreateDirectoryW(targetUserData.c_str(), nullptr);

    auto* envHandler = new EnvironmentCompletedHandler(MakeEnvironmentCallback());

    HRESULT hr = pfnCreate(nullptr, targetUserData.c_str(), nullptr, envHandler);
    envHandler->Release();
    if (FAILED(hr)) {
        NppLog("WebView2 Initialize: CreateEnvironment hr=0x%08X", (unsigned)hr);
        m_isInitializing = false;
        NotifyInitFailed();
        return false;
    }

    NppLog("WebView2 Initialize: started, userData=%ls", targetUserData.c_str());
    return true;
}

void WebView2Viewer::NotifyInitFailed() {
    m_isInitialized = false;
    m_isInitializing = false;
    m_pageReady = false;
    if (m_initFailedCallback) {
        m_initFailedCallback();
    }
}

std::function<HRESULT(HRESULT, ICoreWebView2Environment*)> WebView2Viewer::MakeEnvironmentCallback() {
    return [this, lifetime = m_lifetime](HRESULT result, ICoreWebView2Environment* env) -> HRESULT {
        if (!lifetime || !lifetime->active) return S_OK;
        OnEnvironmentCreated(result, env);
        return S_OK;
    };
}

std::function<HRESULT(HRESULT, ICoreWebView2Controller*)> WebView2Viewer::MakeControllerCallback() {
    return [this, lifetime = m_lifetime](HRESULT result, ICoreWebView2Controller* controller) -> HRESULT {
        if (!lifetime || !lifetime->active) return S_OK;
        OnControllerCreated(result, controller);
        return S_OK;
    };
}

void WebView2Viewer::OnEnvironmentCreated(HRESULT result, ICoreWebView2Environment* env) {
    NppLog("OnEnvironmentCreated: hr=0x%08X env=%p", (unsigned)result, (void*)env);
    if (FAILED(result) || !env) {
        m_isInitializing = false;
        NotifyInitFailed();
        return;
    }

    m_pEnvironment = env;
    m_pEnvironment->AddRef();

    auto* controllerHandler = new ControllerCompletedHandler(MakeControllerCallback());
    HRESULT hr = m_pEnvironment->CreateCoreWebView2Controller(m_hParent, controllerHandler);
    controllerHandler->Release();
    if (FAILED(hr)) {
        NppLog("CreateCoreWebView2Controller failed hr=0x%08X", (unsigned)hr);
        NotifyInitFailed();
    }
}

void WebView2Viewer::OnControllerCreated(HRESULT result, ICoreWebView2Controller* controller) {
    m_isInitializing = false;
    NppLog("OnControllerCreated: hr=0x%08X controller=%p", (unsigned)result, (void*)controller);
    if (FAILED(result) || !controller) {
        NotifyInitFailed();
        return;
    }

    m_pController = controller;
    m_pController->AddRef();

    // Immediately resize to fit parent window bounds
    RECT rc = { 0, 0, 450, 700 };
    if (m_hParent && IsWindow(m_hParent)) {
        GetClientRect(m_hParent, &rc);
    }
    m_pController->put_Bounds(rc);
    m_pController->put_IsVisible(m_visible ? TRUE : FALSE);

    HRESULT coreHr = m_pController->get_CoreWebView2(&m_pWebView);
    NppLog("OnControllerCreated: get_CoreWebView2 hr=0x%08X web=%p", (unsigned)coreHr, (void*)m_pWebView);
    if (SUCCEEDED(coreHr) && m_pWebView) {
        MatchSystemDpi(m_hParent, m_pWebView, m_pController);
        // Disable default browser context menus so our clean reader experience takes over
        ICoreWebView2Settings* settings = nullptr;
        if (SUCCEEDED(m_pWebView->get_Settings(&settings)) && settings) {
            settings->put_AreDefaultContextMenusEnabled(FALSE);
            settings->put_IsScriptEnabled(TRUE);
            settings->put_IsStatusBarEnabled(FALSE);
            settings->put_AreDevToolsEnabled(FALSE);
            settings->Release();
        }

        // Register WebMessageReceived handler
        EventRegistrationToken msgToken;
        auto* msgHandler = new WebMessageReceivedHandler(
            [this, lifetime = m_lifetime](ICoreWebView2* sender, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                if (!lifetime->active) return S_OK;
                LPWSTR msgRaw = nullptr;
                if (SUCCEEDED(args->TryGetWebMessageAsString(&msgRaw)) && msgRaw) {
                    OnWebMessageReceived(msgRaw);
                    CoTaskMemFree(msgRaw);
                }
                return S_OK;
            }
        );
        HRESULT messageHr = m_pWebView->add_WebMessageReceived(msgHandler, &msgToken);
        msgHandler->Release();
        if (FAILED(messageHr)) {
            NppLog("add_WebMessageReceived failed hr=0x%08X", (unsigned)messageHr);
            NotifyInitFailed();
            return;
        }

        // Register NavigationStarting handler to open external links in system browser
        EventRegistrationToken navToken;
        auto* navHandler = new NavigationStartingHandler(
            [this, lifetime = m_lifetime](ICoreWebView2* sender, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                if (!lifetime->active) return S_OK;
                LPWSTR uriRaw = nullptr;
                if (SUCCEEDED(args->get_Uri(&uriRaw)) && uriRaw) {
                    std::wstring uri(uriRaw);
                    CoTaskMemFree(uriRaw);

                    if (uri.find(L"http://") == 0 || uri.find(L"https://") == 0) {
                        args->put_Cancel(TRUE);
                        ShellExecuteW(nullptr, L"open", uri.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    }
                }
                return S_OK;
            }
        );
        HRESULT startingHr = m_pWebView->add_NavigationStarting(navHandler, &navToken);
        navHandler->Release();
        if (FAILED(startingHr)) {
            NppLog("add_NavigationStarting failed hr=0x%08X", (unsigned)startingHr);
            NotifyInitFailed();
            return;
        }

        // Register ZoomFactorChanged handler
        EventRegistrationToken zoomToken;
        auto* zoomHandler = new ZoomFactorChangedHandler(
            [this, lifetime = m_lifetime](ICoreWebView2Controller* sender, IUnknown*) -> HRESULT {
                if (!lifetime->active) return S_OK;
                if (sender) {
                    double factor = 1.0;
                    if (SUCCEEDED(sender->get_ZoomFactor(&factor))) {
                        m_zoom = static_cast<float>(factor);
                        if (m_zoomChangeCallback) {
                            m_zoomChangeCallback(m_zoom);
                        }
                    }
                }
                return S_OK;
            }
        );
        m_pController->add_ZoomFactorChanged(zoomHandler, &zoomToken);
        zoomHandler->Release();

        // Forward host-level shortcuts (Ctrl+W, Ctrl+F4, Ctrl+S, Ctrl+Shift+M) back to Notepad++
        EventRegistrationToken accelToken;
        auto* accelHandler = new AcceleratorKeyPressedHandler(
            [this, lifetime = m_lifetime](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* args) -> HRESULT {
                if (!lifetime->active || !args) return S_OK;
                COREWEBVIEW2_KEY_EVENT_KIND kind = COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN;
                if (FAILED(args->get_KeyEventKind(&kind)) ||
                    (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN && kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN)) {
                    return S_OK;
                }
                COREWEBVIEW2_PHYSICAL_KEY_STATUS status = {};
                const bool isRepeat = SUCCEEDED(args->get_PhysicalKeyStatus(&status)) && status.WasKeyDown;
                UINT vk = 0;
                if (FAILED(args->get_VirtualKey(&vk))) return S_OK;
                const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
                if (HandleAcceleratorKey(vk, ctrl, shift, alt, isRepeat)) {
                    args->put_Handled(TRUE);
                }
                return S_OK;
            }
        );
        m_pController->add_AcceleratorKeyPressed(accelHandler, &accelToken);
        accelHandler->Release();

        EventRegistrationToken processToken;
        auto* processHandler = new ProcessFailedHandler([this, lifetime = m_lifetime](ICoreWebView2ProcessFailedEventArgs* args) {
            if (!lifetime->active) return S_OK;
            COREWEBVIEW2_PROCESS_FAILED_KIND kind;
            if (SUCCEEDED(args->get_ProcessFailedKind(&kind)) &&
                (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED ||
                 kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED ||
                 kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_UNRESPONSIVE)) {
                NppLog("WebView2 process failure kind=%u", (unsigned)kind);
                NotifyInitFailed();
            }
            return S_OK;
        });
        HRESULT processHr = m_pWebView->add_ProcessFailed(processHandler, &processToken);
        processHandler->Release();
        if (FAILED(processHr)) {
            NppLog("add_ProcessFailed failed hr=0x%08X", (unsigned)processHr);
            NotifyInitFailed();
            return;
        }

        EventRegistrationToken completedToken;
        auto* completedHandler = new NavigationCompletedHandler([this, lifetime = m_lifetime](ICoreWebView2NavigationCompletedEventArgs* args) {
            if (!lifetime->active) return S_OK;
            BOOL success = FALSE;
            COREWEBVIEW2_WEB_ERROR_STATUS error = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
            args->get_WebErrorStatus(&error);
            if ((FAILED(args->get_IsSuccess(&success)) || !success) &&
                error != COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED) NotifyInitFailed();
            return S_OK;
        });
        HRESULT completedHr = m_pWebView->add_NavigationCompleted(completedHandler, &completedToken);
        completedHandler->Release();
        if (FAILED(completedHr)) {
            NotifyInitFailed();
            return;
        }

        // Pictures of the document folder: the reader asks the document host for them and ServeDocumentImage answers
        // from the folder of the shown document. Registered before the first navigation, it holds for every later
        // folder (a virtual host mapping set after the page had loaded never reached that page).
        if (!m_imageWindow) {
            WNDCLASSW windowClass = {};
            windowClass.lpfnWndProc = ImageWindowProc;
            windowClass.hInstance = PluginModule();
            windowClass.lpszClassName = kPictureWindowClass;
            RegisterClassW(&windowClass); // a second viewer finds it registered
            m_imageWindow = CreateWindowExW(0, kPictureWindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, windowClass.hInstance, nullptr);
            if (m_imageWindow) SetWindowLongPtrW(m_imageWindow, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        }
        EventRegistrationToken resourceToken;
        auto* resourceHandler = new WebResourceRequestedHandler([this, lifetime = m_lifetime](ICoreWebView2WebResourceRequestedEventArgs* args) {
            if (lifetime->active) ServeDocumentImage(args);
            return S_OK;
        });
        HRESULT resourceHr = m_pWebView->add_WebResourceRequested(resourceHandler, &resourceToken);
        resourceHandler->Release();
        const std::wstring documentFilter = std::wstring(L"https://") + kDocumentHost + L"/*";
        if (SUCCEEDED(resourceHr)) resourceHr = m_pWebView->AddWebResourceRequestedFilter(documentFilter.c_str(), COREWEBVIEW2_WEB_RESOURCE_CONTEXT_IMAGE);
        m_imagesServed = SUCCEEDED(resourceHr) && m_imageWindow;
        if (!m_imagesServed) NppLog("Document pictures unavailable: hr=0x%08X", static_cast<unsigned>(resourceHr));

        m_isInitialized = true;
        SetZoom(m_zoom);

        // Navigate to the lightweight Kelk reader shell HTML (~300 KB)
        std::wstring wideShell = BiDiEngine::Utf8ToWide(ReaderShellHtml());
        HRESULT navHr = m_pWebView->NavigateToString(wideShell.c_str());
        NppLog("OnControllerCreated: NavigateToString(%u bytes) hr=0x%08X",
               (unsigned)wideShell.size() * 2, (unsigned)navHr);
        if (FAILED(navHr)) NotifyInitFailed();
    } else {
        NotifyInitFailed();
    }
}

void WebView2Viewer::Resize(int x, int y, int width, int height) {
    if (m_pController) {
        RECT bounds = { x, y, x + width, y + height };
        m_pController->put_Bounds(bounds);
    }
}

void WebView2Viewer::SetVisible(bool visible) {
    m_visible = visible;
    if (m_pController) {
        m_pController->put_IsVisible(visible ? TRUE : FALSE);
    }
    // A loaded page that is hidden asks WebView2 to drop to low memory (it may page memory out); shown again, it
    // goes back to normal. A page still loading keeps the normal level, so the load is not slowed.
    if (!m_pWebView || (!visible && !m_pageReady)) return;
    ICoreWebView2_19* webView19 = nullptr;
    if (SUCCEEDED(m_pWebView->QueryInterface(IID_ICoreWebView2_19, reinterpret_cast<void**>(&webView19))) && webView19) {
        webView19->put_MemoryUsageTargetLevel(visible ? COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_NORMAL
                                                      : COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW);
        webView19->Release();
    }
}

void WebView2Viewer::NotifyParentWindowPositionChanged() {
    if (m_pController) {
        m_pController->NotifyParentWindowPositionChanged();
    }
}

void WebView2Viewer::Focus() {
    if (m_pController) {
        m_pController->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }
}

void WebView2Viewer::SetZoom(float zoomFactor) {
    m_zoom = zoomFactor;
    if (m_pController) {
        m_pController->put_ZoomFactor(static_cast<double>(zoomFactor));
    }
}

void WebView2Viewer::SetTheme(bool isDark, const std::wstring& themeId) {
    m_currentDark = isDark;
    m_currentThemeId = themeId;
    PostJson(L"{\"type\":\"setTheme\",\"isDark\":" + std::wstring(isDark ? L"true" : L"false") +
             L",\"themeId\":\"" + EscapeJsonString(themeId) + L"\"}");
}

void WebView2Viewer::SetBiDi(bool isBiDi) {
    m_currentBiDi = isBiDi;
    PostJson(L"{\"type\":\"setBiDi\",\"isBiDi\":" + std::wstring(isBiDi ? L"true" : L"false") + L"}");
}

namespace {
class FindStartedHandler : public ICoreWebView2FindStartCompletedHandler {
    LONG m_ref = 1;
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (riid != IID_IUnknown && riid != IID_ICoreWebView2FindStartCompletedHandler) return E_NOINTERFACE;
        *object = static_cast<ICoreWebView2FindStartCompletedHandler*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG ref = InterlockedDecrement(&m_ref); if (!ref) delete this; return ref; }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode) override {
        if (FAILED(errorCode)) NppLog("Find start failed hr=0x%08X", (unsigned)errorCode);
        return S_OK;
    }
};


}

void WebView2Viewer::ScrollToAnchor(const std::wstring& fragment) {
    PostJson(L"{\"type\":\"scrollToAnchor\",\"id\":\"" + EscapeJsonString(fragment) + L"\"}");
}

void WebView2Viewer::PostNotice(const std::wstring& text) {
    PostJson(L"{\"type\":\"notice\",\"text\":\"" + EscapeJsonString(text) + L"\"}");
}

// Edge's own find bar (ICoreWebView2Find, runtime 1.0.2849+), seeded with the reader's selection.
bool WebView2Viewer::StartFind(const std::wstring& term) {
    ICoreWebView2_28* webView = nullptr;
    ICoreWebView2Environment15* environment = nullptr;
    ICoreWebView2Find* find = nullptr;
    ICoreWebView2FindOptions* options = nullptr;
    bool started = false;
    if (m_pWebView && m_pEnvironment &&
        SUCCEEDED(m_pWebView->QueryInterface(IID_ICoreWebView2_28, reinterpret_cast<void**>(&webView))) &&
        SUCCEEDED(webView->get_Find(&find)) && find &&
        SUCCEEDED(m_pEnvironment->QueryInterface(IID_ICoreWebView2Environment15, reinterpret_cast<void**>(&environment))) &&
        SUCCEEDED(environment->CreateFindOptions(&options)) && options) {
        options->put_FindTerm(term.c_str());
        options->put_ShouldHighlightAllMatches(TRUE);
        auto* handler = new FindStartedHandler();
        started = SUCCEEDED(find->Start(options, handler));
        handler->Release();
    }
    ReleaseCom(options); ReleaseCom(environment); ReleaseCom(find); ReleaseCom(webView);
    if (!started) PostNotice(Tr("runtime.find"));
    return started;
}

bool WebView2Viewer::ShowPrintDialog() {
    ICoreWebView2_16* webView = nullptr;
    bool shown = m_pWebView && SUCCEEDED(m_pWebView->QueryInterface(IID_ICoreWebView2_16, reinterpret_cast<void**>(&webView))) &&
                 SUCCEEDED(webView->ShowPrintUI(COREWEBVIEW2_PRINT_DIALOG_KIND_BROWSER));
    ReleaseCom(webView);
    if (!shown) PostNotice(Tr("runtime.print"));
    return shown;
}

// Relative images resolve against the document's folder (NavigateToString pages have no base URL): the reader asks
// the document host for them, and ServeDocumentImage reads them from this folder with the export's path rules.
void WebView2Viewer::SetDocumentFolder(const std::wstring& folder) { m_documentFolder = folder; }


namespace {
struct PictureWork {
    std::shared_ptr<WebView2Viewer::ImageRequest> request;
    HMODULE module = nullptr; // a reference on the plugin DLL, released when the callback has returned
};

void CALLBACK ReadPictureOnWorker(PTP_CALLBACK_INSTANCE instance, void* context) {
    std::unique_ptr<PictureWork> work(static_cast<PictureWork*>(context));
    if (work->module) FreeLibraryWhenCallbackReturns(instance, work->module); // Notepad++ may unload the plugin meanwhile
    WebView2Viewer::ImageRequest& request = *work->request;
    try { request.image = HtmlExporter::ReadDocumentImage(request.folder, request.urlPath); } catch (...) { request.image.reset(); }
    request.ready.store(true, std::memory_order_release);
    // only the id travels; a full message queue gets a few more tries before the request waits for the viewer's end
    for (int attempt = 0; attempt < 40 && !PostMessageW(request.window, PictureReadMessage(), 0, request.id); ++attempt) Sleep(50);
}

// 200 with the picture, or a quick 404 (a missing picture must not become a lookup of the made-up host name).
void RespondWithPicture(ICoreWebView2Environment* environment, ICoreWebView2WebResourceRequestedEventArgs* args,
                        const std::optional<HtmlExporter::DocumentImage>& image) {
    IStream* stream = image ? SHCreateMemStream(reinterpret_cast<const BYTE*>(image->bytes.data()), static_cast<UINT>(image->bytes.size())) : nullptr;
    const bool found = image && stream;
    const std::wstring headers = found ? L"Content-Type: " + BiDiEngine::Utf8ToWide(image->mime) + L"\r\nX-Content-Type-Options: nosniff" : L"";
    ICoreWebView2WebResourceResponse* response = nullptr;
    if (environment && SUCCEEDED(environment->CreateWebResourceResponse(stream, found ? 200 : 404, found ? L"OK" : L"Not Found", headers.c_str(), &response)))
        args->put_Response(response);
    ReleaseCom(response);
    ReleaseCom(stream);
}
}

// Everything that can allocate happens before the deferral is taken; from then on every path answers the request,
// completes the deferral and releases it exactly once (in FinishDocumentImage, or in Close for reads still running).
void WebView2Viewer::ServeDocumentImage(ICoreWebView2WebResourceRequestedEventArgs* args) {
    const std::optional<HtmlExporter::DocumentImage> none;
    try {
        const std::wstring prefix = std::wstring(L"https://") + kDocumentHost + L"/";
        ICoreWebView2WebResourceRequest* request = nullptr;
        LPWSTR uri = nullptr;
        std::string urlPath;
        if (SUCCEEDED(args->get_Request(&request)) && request && SUCCEEDED(request->get_Uri(&uri)) && uri) {
            const std::wstring address(uri);
            if (address.size() > prefix.size() &&
                CompareStringOrdinal(address.c_str(), static_cast<int>(prefix.size()), prefix.c_str(), static_cast<int>(prefix.size()), TRUE) == CSTR_EQUAL)
                urlPath = BiDiEngine::WideToUtf8(address.substr(prefix.size()));
        }
        if (uri) CoTaskMemFree(uri);
        ReleaseCom(request);
        if (urlPath.empty() || m_documentFolder.empty() || !m_imageWindow) { RespondWithPicture(m_pEnvironment, args, none); return; }
        auto job = std::make_shared<ImageRequest>();
        job->id = g_nextPictureId++;
        job->window = m_imageWindow;
        job->folder = m_documentFolder;
        job->urlPath = std::move(urlPath);
        auto work = std::make_unique<PictureWork>();
        work->request = job;
        m_imageRequests.reserve(m_imageRequests.size() + 1);
        if (FAILED(args->GetDeferral(&job->deferral)) || !job->deferral) { RespondWithPicture(m_pEnvironment, args, none); return; }
        job->args = args;
        args->AddRef();
        m_imageRequests.push_back(job); // capacity reserved above: cannot throw
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&ReadPictureOnWorker), &work->module);
        if (TrySubmitThreadpoolCallback(ReadPictureOnWorker, work.get(), nullptr)) {
            work.release(); // the callback owns it now
        } else {
            if (work->module) FreeLibrary(work->module);
            job->ready = true; // no pool: answer "not found" at once rather than read on the UI thread
            FinishDocumentImage(job->id);
        }
    } catch (...) {
        RespondWithPicture(m_pEnvironment, args, none); // nothing was taken yet: never let an exception into WebView2
    }
}

void WebView2Viewer::FinishDocumentImage(LPARAM id) {
    auto it = std::find_if(m_imageRequests.begin(), m_imageRequests.end(), [id](const auto& open) { return open->id == id; });
    if (it == m_imageRequests.end()) return; // the viewer was closed meanwhile, or another viewer's request
    const std::shared_ptr<ImageRequest> job = std::move(*it);
    m_imageRequests.erase(it);
    const std::optional<HtmlExporter::DocumentImage> none;
    try { RespondWithPicture(m_pEnvironment, job->args, job->ready.load(std::memory_order_acquire) ? job->image : none); } catch (...) {}
    job->deferral->Complete();
    ReleaseCom(job->deferral);
    ReleaseCom(job->args);
}

LRESULT CALLBACK WebView2Viewer::ImageWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == PictureReadMessage()) {
        if (auto* viewer = reinterpret_cast<WebView2Viewer*>(GetWindowLongPtrW(window, GWLP_USERDATA))) viewer->FinishDocumentImage(lParam);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void WebView2Viewer::SetDocumentState(const std::wstring& kind, const std::wstring& bufferId, const std::wstring& value) {
    PostJson(L"{\"type\":\"documentState\",\"kind\":\"" + EscapeJsonString(kind) + L"\",\"bufferId\":\"" + EscapeJsonString(bufferId) + L"\",\"value\":\"" + EscapeJsonString(value) + L"\"}");
}

void WebView2Viewer::SyncUiState(const PluginConfig& config) {
    std::wstringstream json;
    json << L"{\"type\":\"settings\",\"sync\":" << (config.syncWithCaret ? L"true" : L"false")
         << L",\"bidi\":" << (config.isSmartBiDiEnabled ? L"true" : L"false")
         << L",\"darkMode\":" << config.darkModeOverride
         << L",\"darkModeApplicable\":" << (config.theme == ReaderTheme::FollowNpp ? L"true" : L"false")
         << L",\"themeId\":\"" << EscapeJsonString(config.ThemeId()) << L"\""
         << L",\"zoomPercent\":" << static_cast<int>(config.zoomLevel * 100.0f + 0.5f)
         << L",\"autoShow\":" << (config.autoShowPanel ? L"true" : L"false")
         << L",\"hideEditor\":" << (config.hideEditor ? L"true" : L"false")
         << L",\"outline\":" << (config.showOutline ? L"true" : L"false")
         << L",\"fontSizePx\":" << config.contentFontSizePx
         << L",\"lineHeightPercent\":" << config.contentLineHeightPercent
         << L",\"maxWidthPx\":" << config.contentMaxWidthPx
         << L",\"wideTables\":" << (config.wideTables ? L"true" : L"false")
         << L",\"outlineWidthPx\":" << config.outlineWidthPx
         << L",\"language\":\"" << (ReaderTextRussian() ? L"ru" : L"en") << L"\""
         << L",\"languageSetting\":\"" << EscapeJsonString(config.readerLanguage) << L"\"}";
    PostJson(json.str());
}

bool WebView2Viewer::ReportOperationResult(const std::wstring& operation, const OperationResult& result, const std::wstring& requestId) {
    const wchar_t* status = L"failed";
    switch (result.status) {
        case OperationStatus::Succeeded: status = L"succeeded"; break;
        case OperationStatus::Cancelled: status = L"cancelled"; break;
        case OperationStatus::Partial: status = L"partial"; break;
        case OperationStatus::Failed: break;
    }
    return PostJson(L"{\"type\":\"operationResult\",\"operation\":\"" + EscapeJsonString(operation) +
        L"\",\"status\":\"" + status + L"\",\"error\":" + std::to_wstring(result.error) +
        L",\"detail\":\"" + EscapeJsonString(result.detail) + L"\",\"recoveryPath\":\"" +
        EscapeJsonString(result.recoveryPath) + L"\",\"requestId\":\"" + EscapeJsonString(requestId) + L"\"}");
}

void WebView2Viewer::NotifyBufferClosed(const std::wstring& bufferId) {
    if (m_renderedBufferId == bufferId) m_renderedBufferId.clear();
    if (m_pendingRender.bufferId == bufferId) {
        m_pendingRender = {};
        ++m_renderSequence;
    }
    PostJson(L"{\"type\":\"bufferClosed\",\"bufferId\":\"" + EscapeJsonString(bufferId) + L"\"}");
}

bool WebView2Viewer::IsCurrentRender(const CheckboxRequest& request) const {
    return IsPageReady() && request.bufferId == m_renderedBufferId && request.renderRevision == m_renderSequence;
}

bool WebView2Viewer::PostJson(const std::wstring& json) {
    if (!m_isInitialized || !m_pageReady) return false;
#ifdef NPP_READER_TESTING
    if (m_testPostJson) return SUCCEEDED(m_testPostJson(json));
#endif
    return m_pWebView && SUCCEEDED(m_pWebView->PostWebMessageAsJson(json.c_str()));
}

void WebView2Viewer::ScrollToLine(int line) {
    if (line >= 0) PostJson(L"{\"type\":\"scrollToLine\",\"line\":" + std::to_wstring(line) + L"}");
}

void WebView2Viewer::ExecuteScript(const std::wstring& script) {
    if (m_isInitialized && m_pWebView) {
        m_pWebView->ExecuteScript(script.c_str(), nullptr);
    }
}

bool WebView2Viewer::UpdateMarkdown(const std::string& markdownUtf8, const std::wstring& title, bool isDark, bool isBiDi, int caretLine, const std::wstring& bufferId) {
    const ULONGLONG sequence = ++m_renderSequence;
    m_currentDark = isDark;
    m_currentBiDi = isBiDi;

    bool hasTransport = m_pWebView != nullptr;
#ifdef NPP_READER_TESTING
    hasTransport = hasTransport || static_cast<bool>(m_testPostJson);
#endif
    if (!m_isInitialized || !hasTransport || !m_pageReady) {
        NppLog("UpdateMarkdown: queued pending (init=%d web=%d ready=%d bytes=%u)",
               (int)m_isInitialized, (int)(m_pWebView != nullptr), (int)m_pageReady, (unsigned)markdownUtf8.size());
        m_pendingRender.valid = true;
        m_pendingRender.markdown = markdownUtf8;
        m_pendingRender.title = title;
        m_pendingRender.isDark = isDark;
        m_pendingRender.isBiDi = isBiDi;
        m_pendingRender.caretLine = caretLine;
        m_pendingRender.bufferId = bufferId;
        return false;
    }

    std::wstringstream json;
    json << L"{\"type\":\"render\""
         << L",\"markdown\":\"" << EscapeJsonString(markdownUtf8) << L"\""
         << L",\"title\":\"" << EscapeJsonString(title) << L"\""
         << L",\"isDark\":" << (isDark ? L"true" : L"false")
         << L",\"themeId\":\"" << EscapeJsonString(m_currentThemeId) << L"\""
         << L",\"isBiDi\":" << (isBiDi ? L"true" : L"false")
         << L",\"caretLine\":" << caretLine
         << L",\"bufferId\":\"" << EscapeJsonString(bufferId) << L"\""
         << L",\"lang\":\"" << BiDiEngine::Utf8ToWide(BiDiEngine::DocumentLanguage(markdownUtf8)) << L"\""
         << L",\"renderRevision\":\"" << sequence << L"\""
         << L",\"docBase\":\"" << (m_documentFolder.empty() || !m_imagesServed ? L""
             : std::wstring(L"https://") + kDocumentHost + L"/" + BiDiEngine::Utf8ToWide(HtmlExporter::DocumentFolderToken(m_documentFolder)) + L"/") << L"\""
         << L"}";

    bool posted = PostJson(json.str());
    if (posted && sequence == m_renderSequence) {
        m_pendingRender = {};
        m_renderedBufferId = bufferId;
    }
    NppLog("UpdateMarkdown: posted=%d (bytes=%u)", (int)posted, (unsigned)markdownUtf8.size());
    return posted;
}

bool WebView2Viewer::HandleAcceleratorKey(UINT virtualKey, bool ctrl, bool shift, bool alt, bool isRepeat) {
    return m_hostShortcutCallback && m_hostShortcutCallback(virtualKey, ctrl, shift, alt, isRepeat);
}

void WebView2Viewer::OnWebMessageReceived(const std::wstring& message) {
    // Only the command name: payloads carry link targets, search text and document paths.
    const std::string command = BiDiEngine::WideToUtf8(message.substr(0, (std::min)(message.find(L':'), static_cast<size_t>(40))));
    NppLog("OnWebMessageReceived: %s (%u chars)", command.c_str(), static_cast<unsigned>(message.size()));

    const std::wstring prefixError = L"jsError:";
    if (message.find(prefixError) == 0) {
        std::string errUtf8 = BiDiEngine::WideToUtf8(message.substr(prefixError.length()));
        NppLog("JavaScript Exception: %s", errUtf8.c_str());
        return;
    }

    if (message == L"pageLoaded") {
        m_pageReady = true;
        NppLog("OnWebMessageReceived: pageLoaded");
        PendingRender pending = std::exchange(m_pendingRender, {});
        if (m_pageReadyCallback) {
            m_pageReadyCallback();
        } else if (pending.valid) {
            const ULONGLONG expectedSequence = m_renderSequence + 1;
            if (!UpdateMarkdown(pending.markdown, pending.title, pending.isDark, pending.isBiDi, pending.caretLine, pending.bufferId) &&
                m_renderSequence == expectedSequence && !m_pendingRender.valid) m_pendingRender = std::move(pending);
        }
        return;
    }

    const std::wstring prefixCheckbox = L"toggleCheckbox:";
    const std::wstring prefixTheme = L"selectTheme:";
    if (message.rfind(prefixTheme, 0) == 0) {
        if (m_selectThemeCallback) m_selectThemeCallback(message.substr(prefixTheme.size()));
        return;
    }
    if (message.find(prefixCheckbox) == 0) {
        CheckboxRequest request;
        if (ParseCheckboxRequest(message.substr(prefixCheckbox.length()), request) && m_checkboxCallback) m_checkboxCallback(request);
        return;
    }

    const std::wstring prefixJump = L"jumpToLine:";
    if (message.find(prefixJump) == 0) {
        int line = _wtoi(message.substr(prefixJump.length()).c_str());
        if (m_jumpToLineCallback) {
            m_jumpToLineCallback(line);
        }
        return;
    }

    if (message == L"toggleSync") {
        if (m_syncCallback) m_syncCallback();
        return;
    }
    if (message == L"print") { ShowPrintDialog(); return; }
    if (message == L"find" || message.starts_with(L"find:")) { StartFind(message.size() > 5 ? message.substr(5, 256) : L""); return; }

    if (message == L"toggleDark") {
        if (m_themeCallback) m_themeCallback();
        return;
    }

    if (message == L"toggleBiDi") {
        if (m_bidiCallback) m_bidiCallback();
        return;
    }
    if (m_settingsCallback) m_settingsCallback(message);
}
