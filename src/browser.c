/* browser tabs on WebView2.

   WebView2 is heavy, so nothing of it exists until a browser tab is loaded:
   - the environment is created for the first page and released with the last one
   - each loaded tab has one controller; a tab in the back is invisible and suspended
   - a restored tab holds only its URL until it is selected */
#define COBJMACROS
#define CONST_VTABLE
#include <windows.h>
#include <windowsx.h>
#include <objbase.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "WebView2.h"
#include "browser.h"
#include "tabs.h"
#include "ui.h"
#include "settings.h"
#define THEME_AREA 1
#include "theme.h"

#define BAR_H 34
#define BUTTON_W 30
#define BUTTONS 3 /* back, forward, reload */
#define BLANK L"about:blank"

#define MSG_FOCUS (WM_APP + 1)
#define MSG_ADDRESS (WM_APP + 2)
#define MSG_DEAD (WM_APP + 3) /* the browser process is gone */

typedef struct
{
    int id;
    int want;    /* the person asked for the page to be loaded */
    int pending; /* its controller is being created */
    int visible, canBack, canForward;
    int shown, hot;       /* on screen; the button under the mouse */
    HWND host, address;   /* each page has its own, so that two can be side by side */
    const wchar_t *error; /* shown in place of the page */
    ICoreWebView2Controller *controller;
    ICoreWebView2 *view;
    wchar_t url[BROWSER_URL_MAX], title[256];
} Page;

static HWND g_main;
static HINSTANCE g_inst;
static Page *g_pages[TABS_MAX];
static ICoreWebView2Environment *g_env;
static int g_envPending, g_pending, g_lastId, g_dead;

/* interfaces we ask for or answer to, from WebView2.idl */
static const IID IID_View3 = {0xA0D6DF20, 0x3B92, 0x416D, {0xAA, 0x0C, 0x43, 0x7A, 0x9C, 0x72, 0x78, 0x57}};
static const IID IID_EnvDone = {0x4E8A3389, 0xC9D8, 0x4BD2, {0xB6, 0xB5, 0x12, 0x4F, 0xEE, 0x6C, 0xC1, 0x4D}};
static const IID IID_ControllerDone = {0x6C4819F3, 0xC9B7, 0x4260, {0x81, 0x27, 0xC9, 0xF5, 0xBD, 0xE7, 0xF6, 0x8C}};
static const IID IID_SourceChanged = {0x3C067F9F, 0x5388, 0x4772, {0x8B, 0x48, 0x79, 0xF7, 0xEF, 0x1A, 0xB3, 0x7C}};
static const IID IID_HistoryChanged = {0xC79A420C, 0xEFD9, 0x4058, {0x92, 0x95, 0x3E, 0x8B, 0x4B, 0xCA, 0xB6, 0x45}};
static const IID IID_TitleChanged = {0xF5F2B923, 0x953E, 0x4042, {0x9F, 0x95, 0xF3, 0xA1, 0x18, 0xE1, 0xAF, 0xD4}};
static const IID IID_NewWindow = {0xD4C185FE, 0xC81C, 0x4989, {0x97, 0xAF, 0x2D, 0x3F, 0xA7, 0xAB, 0x56, 0x51}};
static const IID IID_Accelerator = {0xB29C7E28, 0xFA79, 0x41A8, {0x8E, 0x44, 0x65, 0x81, 0x1C, 0x76, 0xDC, 0xB2}};
static const IID IID_ProcessFailed = {0x79E0AEA4, 0x990B, 0x42D9, {0xAA, 0x1D, 0x0F, 0xCC, 0x2E, 0x5B, 0xC7, 0xF1}};
static const IID IID_Focus = {0x05EA24BD, 0x6452, 0x4926, {0x90, 0x14, 0x4B, 0x82, 0xB4, 0x98, 0x13, 0x5D}};
static const IID IID_Suspended = {0x00F206A7, 0x9D17, 0x4605, {0x91, 0xF6, 0x4E, 0x8E, 0x4D, 0xE1, 0x92, 0xE3}};

/* in the order of ENGINE_* */
static const struct
{
    const wchar_t *home, *search;
} g_engines[ENGINES] = {
    {L"https://www.google.com/", L"https://www.google.com/search?q="},
    {L"https://www.bing.com/", L"https://www.bing.com/search?q="},
    {L"https://duckduckgo.com/", L"https://duckduckgo.com/?q="},
    {L"https://www.yahoo.co.jp/", L"https://search.yahoo.co.jp/search?p="},
};

static Page *Find(int id)
{
    int i;
    for (i = 0; i < TABS_MAX; i++)
        if (g_pages[i] && g_pages[i]->id == id)
            return g_pages[i];
    return NULL;
}

static void Repaint(const Page *p)
{
    if (p)
        InvalidateRect(p->host, NULL, FALSE);
}

/* ---- COM callbacks: one object shape for all of them ---- */

typedef struct
{
    const void *vtbl;
    LONG refs;
    const IID *iid;
    int id; /* the page, which may be gone by the time of the call */
} Handler;

static HRESULT STDMETHODCALLTYPE Query(void *self, REFIID riid, void **out)
{
    Handler *h = (Handler *)self;
    if (!IsEqualIID(riid, &IID_IUnknown) && !IsEqualIID(riid, h->iid))
    {
        *out = NULL;
        return E_NOINTERFACE;
    }
    *out = self;
    InterlockedIncrement(&h->refs);
    return S_OK;
}

static ULONG STDMETHODCALLTYPE AddRef(void *self)
{
    return InterlockedIncrement(&((Handler *)self)->refs);
}

static ULONG STDMETHODCALLTYPE Release(void *self)
{
    LONG n = InterlockedDecrement(&((Handler *)self)->refs);
    if (!n)
        free(self);
    return n;
}

static void *NewHandler(const void *vtbl, const IID *iid, int id)
{
    Handler *h = (Handler *)calloc(1, sizeof(*h));
    if (!h)
        return NULL;
    h->vtbl = vtbl;
    h->refs = 1;
    h->iid = iid;
    h->id = id;
    return h;
}

#define VTBL(type, name, invoke)                                                                  \
    static const type##Vtbl name = {(HRESULT(STDMETHODCALLTYPE *)(type *, REFIID, void **))Query, \
                                    (ULONG(STDMETHODCALLTYPE *)(type *))AddRef,                   \
                                    (ULONG(STDMETHODCALLTYPE *)(type *))Release, invoke}

/* ---- the life of the WebView2 objects ---- */

static void Drop(Page *p)
{
    if (p->view)
        ICoreWebView2_Release(p->view);
    if (p->controller)
    {
        ICoreWebView2Controller_Close(p->controller);
        ICoreWebView2Controller_Release(p->controller);
    }
    p->view = NULL;
    p->controller = NULL;
    p->visible = p->canBack = p->canForward = 0;
}

/* with no page left, let go of the environment so that the processes exit */
static void ReleaseIfIdle(void)
{
    int i;
    if (!g_env || g_pending)
        return;
    for (i = 0; i < TABS_MAX; i++)
        if (g_pages[i] && g_pages[i]->controller)
            return;
    ICoreWebView2Environment_Release(g_env);
    g_env = NULL;
}

static void Fail(Page *p, const wchar_t *error)
{
    p->want = 0; /* the next selection tries again */
    p->error = error;
    Repaint(p);
}

static HRESULT STDMETHODCALLTYPE OnSuspended(ICoreWebView2TrySuspendCompletedHandler *self, HRESULT error, BOOL ok)
{
    (void)self;
    (void)error;
    (void)ok;
    return S_OK;
}
VTBL(ICoreWebView2TrySuspendCompletedHandler, g_suspendedVtbl, OnSuspended);

/* invisible first: TrySuspend refuses a visible page */
static void Conceal(Page *p)
{
    ICoreWebView2_3 *v3 = NULL;
    if (!p || !p->controller || !p->visible)
        return;
    p->visible = 0;
    ICoreWebView2Controller_put_IsVisible(p->controller, FALSE);
    if (SUCCEEDED(ICoreWebView2_QueryInterface(p->view, &IID_View3, (void **)&v3)))
    {
        ICoreWebView2TrySuspendCompletedHandler *done = NewHandler(&g_suspendedVtbl, &IID_Suspended, p->id);
        if (done)
        {
            ICoreWebView2_3_TrySuspend(v3, done); /* it may refuse, e.g. while playing sound */
            ICoreWebView2TrySuspendCompletedHandler_Release(done);
        }
        ICoreWebView2_3_Release(v3);
    }
}

static void Reveal(Page *p)
{
    ICoreWebView2_3 *v3 = NULL;
    if (!p || !p->controller || p->visible)
        return;
    p->visible = 1;
    if (SUCCEEDED(ICoreWebView2_QueryInterface(p->view, &IID_View3, (void **)&v3)))
    {
        ICoreWebView2_3_Resume(v3);
        ICoreWebView2_3_Release(v3);
    }
    ICoreWebView2Controller_put_IsVisible(p->controller, TRUE);
}

static void Bounds(Page *p)
{
    RECT r;
    GetClientRect(p->host, &r);
    r.top = BAR_H;
    if (r.bottom < r.top)
        r.bottom = r.top;
    ICoreWebView2Controller_put_Bounds(p->controller, r);
}

/* the address box follows the shown page, unless something is being typed */
static void ShowAddress(Page *p, int force)
{
    const wchar_t *url = wcscmp(p->url, BLANK) ? p->url : L"";
    wchar_t now[BROWSER_URL_MAX];
    if (!force && GetFocus() == p->address && SendMessageW(p->address, EM_GETMODIFY, 0, 0))
        return;
    GetWindowTextW(p->address, now, ARRAYSIZE(now));
    if (!wcscmp(now, url))
        return; /* setting it again would lose the selection */
    SetWindowTextW(p->address, url);
    if (GetFocus() == p->address)
        SendMessageW(p->address, EM_SETSEL, 0, -1); /* typing replaces it */
}

static HRESULT STDMETHODCALLTYPE OnSource(ICoreWebView2SourceChangedEventHandler *self, ICoreWebView2 *view,
                                          ICoreWebView2SourceChangedEventArgs *args)
{
    Page *p = Find(((Handler *)self)->id);
    LPWSTR url = NULL;
    (void)args;
    if (p && SUCCEEDED(ICoreWebView2_get_Source(view, &url)) && url)
    {
        wcsncpy_s(p->url, BROWSER_URL_MAX, url, _TRUNCATE);
        ShowAddress(p, 0);
    }
    CoTaskMemFree(url);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE OnHistory(ICoreWebView2HistoryChangedEventHandler *self, ICoreWebView2 *view,
                                           IUnknown *args)
{
    Page *p = Find(((Handler *)self)->id);
    BOOL back = FALSE, forward = FALSE;
    (void)args;
    if (!p)
        return S_OK;
    ICoreWebView2_get_CanGoBack(view, &back);
    ICoreWebView2_get_CanGoForward(view, &forward);
    p->canBack = back;
    p->canForward = forward;
    Repaint(p);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE OnTitle(ICoreWebView2DocumentTitleChangedEventHandler *self, ICoreWebView2 *view,
                                         IUnknown *args)
{
    Page *p = Find(((Handler *)self)->id);
    LPWSTR title = NULL;
    (void)args;
    if (p && SUCCEEDED(ICoreWebView2_get_DocumentTitle(view, &title)) && title)
    {
        wcsncpy_s(p->title, ARRAYSIZE(p->title), title, _TRUNCATE);
        PostMessageW(g_main, WM_APP_BROWSER, BROWSER_TITLE, 0);
    }
    CoTaskMemFree(title);
    return S_OK;
}

/* links that want a new window become tabs */
static HRESULT STDMETHODCALLTYPE OnNewWindow(ICoreWebView2NewWindowRequestedEventHandler *self, ICoreWebView2 *view,
                                             ICoreWebView2NewWindowRequestedEventArgs *args)
{
    LPWSTR url = NULL;
    BOOL byUser = FALSE;
    (void)self;
    (void)view;
    ICoreWebView2NewWindowRequestedEventArgs_put_Handled(args, TRUE);
    ICoreWebView2NewWindowRequestedEventArgs_get_IsUserInitiated(args, &byUser);
    if (byUser && SUCCEEDED(ICoreWebView2NewWindowRequestedEventArgs_get_Uri(args, &url)) && url)
    {
        wchar_t *copy = _wcsdup(url); /* not from inside the callback */
        if (copy && !PostMessageW(g_main, WM_APP_BROWSER, BROWSER_NEWTAB, (LPARAM)copy))
            free(copy);
    }
    CoTaskMemFree(url);
    return S_OK;
}

/* keys go to the browser's process while a page has the focus: pick out ours */
static HRESULT STDMETHODCALLTYPE OnKey(ICoreWebView2AcceleratorKeyPressedEventHandler *self,
                                       ICoreWebView2Controller *controller,
                                       ICoreWebView2AcceleratorKeyPressedEventArgs *args)
{
    COREWEBVIEW2_KEY_EVENT_KIND kind;
    UINT vk = 0;
    int mods;
    Page *p = Find(((Handler *)self)->id);
    (void)controller;
    if (!p)
        return S_OK;
    ICoreWebView2AcceleratorKeyPressedEventArgs_get_KeyEventKind(args, &kind);
    if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN && kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN)
        return S_OK;
    ICoreWebView2AcceleratorKeyPressedEventArgs_get_VirtualKey(args, &vk);
    mods = (GetKeyState(VK_CONTROL) < 0 ? FCONTROL : 0) | (GetKeyState(VK_SHIFT) < 0 ? FSHIFT : 0) |
           (GetKeyState(VK_MENU) < 0 ? FALT : 0);
    if (mods == FCONTROL && vk == 'L')
        PostMessageW(p->host, MSG_ADDRESS, 0, 0);
    else if (!SendMessageW(g_main, WM_APP_BROWSER, BROWSER_KEY, MAKELPARAM(vk, mods)))
        return S_OK; /* the page's own key: Ctrl+F, F5 and so on */
    ICoreWebView2AcceleratorKeyPressedEventArgs_put_Handled(args, TRUE);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE OnFailed(ICoreWebView2ProcessFailedEventHandler *self, ICoreWebView2 *view,
                                          ICoreWebView2ProcessFailedEventArgs *args)
{
    COREWEBVIEW2_PROCESS_FAILED_KIND kind;
    Page *p = Find(((Handler *)self)->id);
    (void)view;
    if (p && SUCCEEDED(ICoreWebView2ProcessFailedEventArgs_get_ProcessFailedKind(args, &kind)) &&
        kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED)
        PostMessageW(p->host, MSG_DEAD, 0, 0);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE OnFocus(ICoreWebView2FocusChangedEventHandler *self,
                                         ICoreWebView2Controller *controller, IUnknown *args)
{
    (void)controller;
    (void)args;
    PostMessageW(g_main, WM_APP_BROWSER, BROWSER_FOCUS, ((Handler *)self)->id);
    return S_OK;
}
VTBL(ICoreWebView2FocusChangedEventHandler, g_focusVtbl, OnFocus);

VTBL(ICoreWebView2SourceChangedEventHandler, g_sourceVtbl, OnSource);
VTBL(ICoreWebView2HistoryChangedEventHandler, g_historyVtbl, OnHistory);
VTBL(ICoreWebView2DocumentTitleChangedEventHandler, g_titleVtbl, OnTitle);
VTBL(ICoreWebView2NewWindowRequestedEventHandler, g_newWindowVtbl, OnNewWindow);
VTBL(ICoreWebView2AcceleratorKeyPressedEventHandler, g_keyVtbl, OnKey);
VTBL(ICoreWebView2ProcessFailedEventHandler, g_failedVtbl, OnFailed);

/* the view keeps its own reference to each handler until the controller closes */
#define LISTEN(event, type, vtbl, iid)                    \
    do                                                    \
    {                                                     \
        type *h = (type *)NewHandler(&vtbl, &iid, p->id); \
        EventRegistrationToken token;                     \
        if (h)                                            \
        {                                                 \
            event(h, &token);                             \
            type##_Release(h);                            \
        }                                                 \
    } while (0)
#define ON_SOURCE(h, t) ICoreWebView2_add_SourceChanged(p->view, h, t)
#define ON_HISTORY(h, t) ICoreWebView2_add_HistoryChanged(p->view, h, t)
#define ON_TITLE(h, t) ICoreWebView2_add_DocumentTitleChanged(p->view, h, t)
#define ON_WINDOW(h, t) ICoreWebView2_add_NewWindowRequested(p->view, h, t)
#define ON_FAILED(h, t) ICoreWebView2_add_ProcessFailed(p->view, h, t)
#define ON_FOCUS(h, t) ICoreWebView2Controller_add_GotFocus(p->controller, h, t)
#define ON_KEY(h, t) ICoreWebView2Controller_add_AcceleratorKeyPressed(p->controller, h, t)

static void Navigate(Page *p)
{
    if (FAILED(ICoreWebView2_Navigate(p->view, p->url)))
        ICoreWebView2_Navigate(p->view, BLANK);
}

static void Focus(Page *p)
{
    if (!p || !IsWindowVisible(p->host))
        return;
    if (p->controller && wcscmp(p->url, BLANK))
        ICoreWebView2Controller_MoveFocus(p->controller, COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    else
    {
        SetFocus(p->address);
        SendMessageW(p->address, EM_SETSEL, 0, -1);
    }
}

static HRESULT STDMETHODCALLTYPE OnController(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *self,
                                              HRESULT error, ICoreWebView2Controller *controller)
{
    Page *p = Find(((Handler *)self)->id);
    g_pending--;
    if (p)
        p->pending = 0;
    if (!p || g_dead) /* the tab was closed while we waited */
    {
        if (controller)
            ICoreWebView2Controller_Close(controller);
        ReleaseIfIdle();
        return S_OK;
    }
    if (FAILED(error) || !controller ||
        FAILED(ICoreWebView2Controller_get_CoreWebView2(controller, &p->view)))
    {
        if (controller)
            ICoreWebView2Controller_Close(controller);
        Fail(p, L"ページを作成できませんでした。タブをクリックすると再試行します。");
        ReleaseIfIdle();
        return S_OK;
    }
    ICoreWebView2Controller_AddRef(controller);
    p->controller = controller;
    p->visible = 1; /* a new controller is visible */
    LISTEN(ON_SOURCE, ICoreWebView2SourceChangedEventHandler, g_sourceVtbl, IID_SourceChanged);
    LISTEN(ON_HISTORY, ICoreWebView2HistoryChangedEventHandler, g_historyVtbl, IID_HistoryChanged);
    LISTEN(ON_TITLE, ICoreWebView2DocumentTitleChangedEventHandler, g_titleVtbl, IID_TitleChanged);
    LISTEN(ON_WINDOW, ICoreWebView2NewWindowRequestedEventHandler, g_newWindowVtbl, IID_NewWindow);
    LISTEN(ON_FAILED, ICoreWebView2ProcessFailedEventHandler, g_failedVtbl, IID_ProcessFailed);
    LISTEN(ON_FOCUS, ICoreWebView2FocusChangedEventHandler, g_focusVtbl, IID_Focus);
    LISTEN(ON_KEY, ICoreWebView2AcceleratorKeyPressedEventHandler, g_keyVtbl, IID_Accelerator);
    Bounds(p);
    Navigate(p);
    if (!p->shown)
        Conceal(p); /* switched away while it was starting */
    else
    {
        /* take the focus only if it is not in use elsewhere */
        HWND focus = GetFocus();
        if (GetForegroundWindow() == g_main && (focus == g_main || focus == p->host || !IsWindowVisible(focus)))
            Focus(p);
    }
    Repaint(p);
    return S_OK;
}
VTBL(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, g_controllerVtbl, OnController);

static void CreateController(Page *p)
{
    ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *done;
    if (p->controller || p->pending)
        return;
    done = NewHandler(&g_controllerVtbl, &IID_ControllerDone, p->id);
    if (!done)
        return;
    p->pending = 1;
    g_pending++;
    if (FAILED(ICoreWebView2Environment_CreateCoreWebView2Controller(g_env, p->host, done)))
    {
        p->pending = 0;
        g_pending--;
        Fail(p, L"ページを作成できませんでした。タブをクリックすると再試行します。");
        ReleaseIfIdle();
    }
    ICoreWebView2CreateCoreWebView2ControllerCompletedHandler_Release(done);
}

#define NO_RUNTIME L"WebView2 を開始できません。Microsoft Edge WebView2 ランタイムを確認してください。"

static HRESULT STDMETHODCALLTYPE OnEnvironment(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *self,
                                               HRESULT error, ICoreWebView2Environment *env)
{
    int i;
    (void)self;
    g_envPending = 0;
    if (g_dead)
        return S_OK;
    if (FAILED(error) || !env)
    {
        for (i = 0; i < TABS_MAX; i++)
            if (g_pages[i] && g_pages[i]->want)
                Fail(g_pages[i], NO_RUNTIME);
        return S_OK;
    }
    ICoreWebView2Environment_AddRef(env);
    g_env = env;
    for (i = 0; i < TABS_MAX; i++)
        if (g_pages[i] && g_pages[i]->want && g_env)
            CreateController(g_pages[i]);
    ReleaseIfIdle(); /* every tab was closed while we waited */
    return S_OK;
}
VTBL(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, g_envVtbl, OnEnvironment);

/* the only place where WebView2 is started */
static void Start(Page *p)
{
    wchar_t base[MAX_PATH], dir[MAX_PATH + 32];
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *done;
    DWORD n;
    HRESULT hr;

    if (g_env)
    {
        CreateController(p);
        return;
    }
    if (g_envPending)
        return; /* OnEnvironment picks up every tab that waits */
    /* the default is a folder next to the exe, which may not be writable */
    n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    if (n && n < MAX_PATH)
    {
        swprintf_s(dir, ARRAYSIZE(dir), L"%s\\PromEditor", base);
        CreateDirectoryW(dir, NULL);
        wcscat_s(dir, ARRAYSIZE(dir), L"\\WebView2");
    }
    else
        dir[0] = L'\0';
    done = NewHandler(&g_envVtbl, &IID_EnvDone, 0);
    if (!done)
        return;
    g_envPending = 1;
    hr = CreateCoreWebView2EnvironmentWithOptions(NULL, dir[0] ? dir : NULL, NULL, done);
    if (FAILED(hr))
    {
        g_envPending = 0;
        Fail(p, NO_RUNTIME);
    }
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler_Release(done);
}

/* ---- the address bar ---- */

static void Normalize(const wchar_t *in, wchar_t *out)
{
    const wchar_t *end;
    size_t host;
    int local;

    while (*in == L' ')
        in++;
    if (!*in)
    {
        wcscpy_s(out, BROWSER_URL_MAX, BLANK);
        return;
    }
    if (wcsstr(in, L"://") || !_wcsnicmp(in, L"about:", 6) || !_wcsnicmp(in, L"data:", 5) ||
        !_wcsnicmp(in, L"edge:", 5))
    {
        wcsncpy_s(out, BROWSER_URL_MAX, in, _TRUNCATE);
        return;
    }
    host = wcscspn(in, L"/?#");
    end = in + host;
    local = !_wcsnicmp(in, L"localhost", 9) && (in[9] == 0 || in[9] == L':' || in[9] == L'/');
    local = local || !wcsncmp(in, L"127.0.0.1", 9);
    if (!wcschr(in, L' ') && (local || wmemchr(in, L'.', end - in) || wmemchr(in, L':', end - in)))
    {
        _snwprintf_s(out, BROWSER_URL_MAX, _TRUNCATE, L"%s%s", local ? L"http://" : L"https://", in);
        return;
    }
    {
        /* anything else is searched for */
        char utf8[1024];
        int i, n = WideCharToMultiByte(CP_UTF8, 0, in, -1, utf8, sizeof(utf8), NULL, NULL);
        const wchar_t *search = g_engines[Settings_Get()->engine].search;
        size_t at = wcslen(search);
        wcscpy_s(out, BROWSER_URL_MAX, search);
        for (i = 0; i + 1 < n && at + 4 < BROWSER_URL_MAX; i++)
        {
            unsigned char c = (unsigned char)utf8[i];
            if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || strchr("-_.~", c))
                out[at++] = c;
            else
                at += swprintf_s(out + at, BROWSER_URL_MAX - at, L"%%%02X", c);
        }
        out[at] = 0;
    }
}

static void Go(Page *p)
{
    wchar_t text[BROWSER_URL_MAX];
    GetWindowTextW(p->address, text, ARRAYSIZE(text));
    Normalize(text, p->url);
    p->want = 1;
    p->error = NULL;
    ShowAddress(p, 1);
    if (p->controller)
    {
        Navigate(p);
        ICoreWebView2Controller_MoveFocus(p->controller, COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }
    else
        Start(p);
    Repaint(p);
}

static LRESULT CALLBACK AddressProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    WNDPROC old = (WNDPROC)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    Page *p = Find((int)GetWindowLongPtrW(GetParent(hwnd), GWLP_USERDATA));
    if (p && msg == WM_KEYDOWN && wp == VK_RETURN)
    {
        Go(p);
        return 0;
    }
    if (p && msg == WM_KEYDOWN && wp == VK_ESCAPE)
    {
        ShowAddress(p, 1);
        Focus(p);
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == 'L' && GetKeyState(VK_CONTROL) < 0)
    {
        SendMessageW(hwnd, EM_SETSEL, 0, -1);
        return 0;
    }
    if (msg == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE || wp == 12)) /* 12: Ctrl+L; no beep */
        return 0;
    return CallWindowProcW(old, hwnd, msg, wp, lp);
}

static RECT Button(int i)
{
    RECT r = {4 + i * BUTTON_W, 3, 4 + (i + 1) * BUTTON_W - 2, BAR_H - 3};
    return r;
}

static int ButtonAt(LPARAM lp)
{
    POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    int i;
    for (i = 0; i < BUTTONS; i++)
    {
        RECT r = Button(i);
        if (PtInRect(&r, pt))
            return i;
    }
    return -1;
}

static int CanPress(const Page *p, int i)
{
    return p && (i == 0 ? p->canBack : i == 1 ? p->canForward
                                              : 1);
}

static void Fill(HDC dc, const RECT *r, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FillRect(dc, r, (HBRUSH)GetStockObject(DC_BRUSH));
}

static void Paint(HWND hwnd)
{
    static const wchar_t *const marks[BUTTONS] = {L"\xE72B", L"\xE72A", L"\xE72C"};
    static HFONT icons;
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    Page *p = Find((int)GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    HGDIOBJ old;
    RECT all, r;
    int i;

    if (!icons)
        icons = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                            L"Segoe MDL2 Assets");
    GetClientRect(hwnd, &all);
    SetBkMode(dc, TRANSPARENT);
    r = all;
    r.bottom = BAR_H;
    Fill(dc, &r, RGB(18, 20, 24));
    SetRect(&r, 4 + BUTTONS * BUTTON_W + 4, 4, all.right - 8, BAR_H - 4);
    Fill(dc, &r, RGB(37, 40, 48));
    old = SelectObject(dc, icons);
    for (i = 0; i < BUTTONS; i++)
    {
        r = Button(i);
        if (p && i == p->hot && CanPress(p, i))
            Fill(dc, &r, RGB(52, 57, 69));
        SetTextColor(dc, CanPress(p, i) ? RGB(190, 194, 204) : RGB(90, 94, 106));
        DrawTextW(dc, marks[i], -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    r = all;
    r.top = BAR_H;
    Fill(dc, &r, RGB(18, 20, 24));
    SelectObject(dc, Ui_Font());
    if (p && !p->controller) /* a loaded page covers this */
    {
        const wchar_t *text = p->error                ? p->error
                              : p->want               ? L"読み込み中…"
                              : wcscmp(p->url, BLANK) ? L"クリックすると読み込みます"
                                                      : L"上の欄に URL か検索する言葉を入力して Enter";
        InflateRect(&r, -20, 0);
        SetTextColor(dc, RGB(150, 155, 166));
        DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    SelectObject(dc, old);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK HostProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    Page *p = Find((int)GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    int i;
    switch (msg)
    {
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        if (!p)
            return 0;
        MoveWindow(p->address, 4 + BUTTONS * BUTTON_W + 12, 8,
                   LOWORD(lp) > BUTTONS * BUTTON_W + 40 ? LOWORD(lp) - BUTTONS * BUTTON_W - 32 : 0, BAR_H - 16, TRUE);
        if (p->controller)
            Bounds(p);
        return 0;
    case WM_COMMAND:
        if (p && HIWORD(wp) == EN_SETFOCUS)
            PostMessageW(g_main, WM_APP_BROWSER, BROWSER_FOCUS, p->id);
        return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, RGB(212, 212, 212));
        SetBkColor((HDC)wp, RGB(37, 40, 48));
        SetDCBrushColor((HDC)wp, RGB(37, 40, 48));
        return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_MOUSEMOVE:
    {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&track);
        if (p && ButtonAt(lp) != p->hot)
        {
            p->hot = ButtonAt(lp);
            Repaint(p);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (p)
            p->hot = -1;
        Repaint(p);
        return 0;
    case WM_LBUTTONDOWN:
        i = ButtonAt(lp);
        if (p)
            PostMessageW(g_main, WM_APP_BROWSER, BROWSER_FOCUS, p->id);
        if (i < 0)
        {
            if (p && GET_Y_LPARAM(lp) >= BAR_H && !p->controller && wcscmp(p->url, BLANK))
                Browser_Load(p->id);
            return 0;
        }
        if (!p || !CanPress(p, i))
            return 0;
        if (!p->controller)
        {
            if (i == 2)
                Browser_Load(p->id);
        }
        else if (i == 0)
            ICoreWebView2_GoBack(p->view);
        else if (i == 1)
            ICoreWebView2_GoForward(p->view);
        else
            ICoreWebView2_Reload(p->view);
        return 0;
    case MSG_FOCUS:
    {
        /* only from nowhere, the main window or a hidden one such as the editor */
        HWND focus = GetFocus();
        if (!focus || focus == g_main || focus == hwnd || !IsWindowVisible(focus))
            Focus(p);
        return 0;
    }
    case MSG_ADDRESS:
        if (p)
        {
            SetFocus(p->address);
            SendMessageW(p->address, EM_SETSEL, 0, -1);
        }
        return 0;
    case MSG_DEAD:
        for (i = 0; i < TABS_MAX; i++)
            if (g_pages[i] && g_pages[i]->controller)
            {
                Drop(g_pages[i]);
                Fail(g_pages[i], L"ブラウザーのプロセスが終了しました。クリックで読み込み直します。");
            }
        ReleaseIfIdle();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ---- what the editor calls ---- */

void Browser_Init(HWND main, HINSTANCE inst)
{
    g_main = main;
    g_inst = inst;
}

/* the windows are made with the tab, so an editor without one has nothing */
static int CreateHost(Page *p)
{
    WNDCLASSW wc = {0};
    WNDPROC old;
    wc.lpfnWndProc = HostProc;
    wc.hInstance = g_inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"PromEditorBrowser";
    RegisterClassW(&wc); /* fails harmlessly after the first time */
    p->host = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                              0, 0, 0, 0, g_main, NULL, g_inst, NULL);
    if (!p->host)
        return 0;
    SetWindowLongPtrW(p->host, GWLP_USERDATA, p->id);
    p->address = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0, p->host,
                                 NULL, g_inst, NULL);
    SendMessageW(p->address, WM_SETFONT, (WPARAM)Ui_Font(), FALSE);
    SendMessageW(p->address, EM_SETLIMITTEXT, BROWSER_URL_MAX - 1, 0);
    old = (WNDPROC)SetWindowLongPtrW(p->address, GWLP_WNDPROC, (LONG_PTR)AddressProc);
    SetWindowLongPtrW(p->address, GWLP_USERDATA, (LONG_PTR)old);
    return 1;
}

int Browser_New(const wchar_t *url)
{
    int i;
    Page *p;
    for (i = 0; i < TABS_MAX && g_pages[i]; i++)
        ;
    if (i == TABS_MAX || (p = (Page *)calloc(1, sizeof(*p))) == NULL)
        return 0;
    p->id = ++g_lastId;
    p->hot = -1;
    wcsncpy_s(p->url, BROWSER_URL_MAX, url && url[0] ? url : g_engines[Settings_Get()->engine].home, _TRUNCATE);
    if (!CreateHost(p))
    {
        free(p);
        return 0;
    }
    g_pages[i] = p;
    ShowAddress(p, 1);
    return p->id;
}

void Browser_Close(int id)
{
    int i;
    for (i = 0; i < TABS_MAX; i++)
        if (g_pages[i] && g_pages[i]->id == id)
        {
            Page *p = g_pages[i];
            Drop(p);
            g_pages[i] = NULL;
            DestroyWindow(p->host);
            free(p);
            ReleaseIfIdle();
            return;
        }
}

void Browser_Show(int id, int x, int y, int width, int height)
{
    Page *p = Find(id);
    if (!p)
        return;
    p->shown = 1;
    MoveWindow(p->host, x, y, width, height, TRUE);
    ShowWindow(p->host, SW_SHOW);
    if (p->controller)
    {
        Bounds(p);
        Reveal(p);
    }
}

void Browser_HideOthers(int keep, int keep2)
{
    int i;
    for (i = 0; i < TABS_MAX; i++)
    {
        Page *p = g_pages[i];
        if (p && p->id != keep && p->id != keep2)
        {
            p->shown = 0;
            Conceal(p);
            ShowWindow(p->host, SW_HIDE);
        }
    }
}

void Browser_Load(int id)
{
    Page *p = Find(id);
    if (!p || p->controller)
        return;
    p->want = 1;
    p->error = NULL;
    Start(p);
    Repaint(p);
}

void Browser_Focus(int id)
{
    Page *p = Find(id);
    if (p)
        PostMessageW(p->host, MSG_FOCUS, 0, 0);
}

void Browser_Moved(void)
{
    int i;
    for (i = 0; i < TABS_MAX; i++)
        if (g_pages[i] && g_pages[i]->shown && g_pages[i]->controller)
            ICoreWebView2Controller_NotifyParentWindowPositionChanged(g_pages[i]->controller);
}

void Browser_Shutdown(void)
{
    int i;
    g_dead = 1; /* late callbacks then clean up and leave */
    for (i = 0; i < TABS_MAX; i++)
        if (g_pages[i])
            Browser_Close(g_pages[i]->id);
    g_pending = 0;
    ReleaseIfIdle();
}

const wchar_t *Browser_Title(int id)
{
    Page *p = Find(id);
    if (!p)
        return L"ブラウザー";
    if (p->title[0] && wcscmp(p->title, BLANK))
        return p->title;
    return wcscmp(p->url, BLANK) ? p->url : L"ブラウザー";
}

const wchar_t *Browser_Url(int id)
{
    Page *p = Find(id);
    return p ? p->url : L"";
}