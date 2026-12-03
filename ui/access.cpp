#include "access.hpp"
#include "dpi.hpp"

#include <mutex>
#include <oleacc.h>

namespace ui {
namespace {
struct Snapshot {
    std::wstring name;
    long role = ROLE_SYSTEM_PANE;
    std::vector<AccessItem> items;
};

class ClientAccessible final : public IAccessible {
public:
    explicit ClientAccessible(HWND hwnd) : hwnd_(hwnd) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (!out) return E_POINTER;
        if (id == IID_IUnknown || id == IID_IDispatch || id == IID_IAccessible) {
            *out = static_cast<IAccessible*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
    ULONG STDMETHODCALLTYPE Release() override {
        const LONG left = InterlockedDecrement(&refs_);
        if (left == 0) delete this;
        return static_cast<ULONG>(left);
    }
    HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT* count) override {
        if (count) *count = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT, LCID, ITypeInfo** info) override {
        if (info) *info = nullptr;
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR*, UINT, LCID, DISPID*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Invoke(DISPID, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*, EXCEPINFO*, UINT*) override {
        return E_NOTIMPL;
    }

    HRESULT STDMETHODCALLTYPE get_accParent(IDispatch** parent) override {
        if (!parent) return E_INVALIDARG;
        *parent = nullptr;
        using ParentFn = HRESULT(WINAPI*)(HWND, DWORD, REFIID, void**);
        static const ParentFn parent_of = [] {
            HMODULE library = LoadLibraryW(L"oleacc.dll");
            return library ? function_cast<ParentFn>(GetProcAddress(library, "AccessibleObjectFromWindow")) : nullptr;
        }();
        if (!parent_of) return E_FAIL;
        return parent_of(hwnd_, OBJID_WINDOW, IID_IDispatch, reinterpret_cast<void**>(parent));
    }
    HRESULT STDMETHODCALLTYPE get_accChildCount(long* count) override {
        if (!count) return E_INVALIDARG;
        *count = static_cast<long>(load().items.size());
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accChild(VARIANT child, IDispatch** out) override {
        if (out) *out = nullptr;
        const long id = child_id(child);
        if (id <= 0) return E_INVALIDARG;
        return S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE get_accName(VARIANT child, BSTR* name) override {
        if (!name) return E_INVALIDARG;
        const auto snap = load();
        const long id = child_id(child);
        if (id == 0) return string_out(snap.name, name);
        if (id < 1 || id > static_cast<long>(snap.items.size())) return E_INVALIDARG;
        return string_out(snap.items[static_cast<std::size_t>(id - 1)].name, name);
    }
    HRESULT STDMETHODCALLTYPE get_accValue(VARIANT child, BSTR* value) override {
        if (!value) return E_INVALIDARG;
        const long id = child_id(child);
        if (id < 1) return empty_string(value);
        const auto snap = load();
        if (id > static_cast<long>(snap.items.size())) return E_INVALIDARG;
        const auto& text = snap.items[static_cast<std::size_t>(id - 1)].value;
        return text.empty() ? empty_string(value) : string_out(text, value);
    }
    HRESULT STDMETHODCALLTYPE get_accDescription(VARIANT, BSTR* value) override { return empty_string(value); }
    HRESULT STDMETHODCALLTYPE get_accRole(VARIANT child, VARIANT* role) override {
        if (!role) return E_INVALIDARG;
        const auto snap = load();
        const long id = child_id(child);
        VariantInit(role);
        role->vt = VT_I4;
        if (id == 0) {
            role->lVal = snap.role;
            return S_OK;
        }
        if (id < 1 || id > static_cast<long>(snap.items.size())) return E_INVALIDARG;
        role->lVal = snap.items[static_cast<std::size_t>(id - 1)].role;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accState(VARIANT child, VARIANT* state) override {
        if (!state) return E_INVALIDARG;
        const long id = child_id(child);
        if (id < 0) return E_INVALIDARG;
        VariantInit(state);
        state->vt = VT_I4;
        state->lVal = STATE_SYSTEM_FOCUSABLE;
        const auto snap = load();
        const long focused = focused_child(snap);
        if (GetFocus() == hwnd_ && id == focused) state->lVal |= STATE_SYSTEM_FOCUSED;
        if (id > 0 && id <= static_cast<long>(snap.items.size()))
            state->lVal |= snap.items[static_cast<std::size_t>(id - 1)].state;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accHelp(VARIANT, BSTR* value) override { return empty_string(value); }
    HRESULT STDMETHODCALLTYPE get_accHelpTopic(BSTR* file, VARIANT, long* topic) override {
        if (file) *file = nullptr;
        if (topic) *topic = 0;
        return S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE get_accKeyboardShortcut(VARIANT, BSTR* value) override { return empty_string(value); }
    HRESULT STDMETHODCALLTYPE get_accFocus(VARIANT* child) override {
        if (!child) return E_INVALIDARG;
        VariantInit(child);
        if (GetFocus() != hwnd_) return S_FALSE;
        child->vt = VT_I4;
        child->lVal = focused_child(load());
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accSelection(VARIANT* children) override {
        if (!children) return E_INVALIDARG;
        VariantInit(children);
        return S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE get_accDefaultAction(VARIANT, BSTR* value) override { return empty_string(value); }
    HRESULT STDMETHODCALLTYPE accSelect(long flags, VARIANT child) override {
        if (child_id(child) != 0) return S_FALSE;
        if (flags & SELFLAG_TAKEFOCUS) SetFocus(hwnd_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accLocation(long* x, long* y, long* w, long* h, VARIANT child) override {
        if (!x || !y || !w || !h) return E_INVALIDARG;
        RECT window{};
        if (!GetWindowRect(hwnd_, &window)) return E_FAIL;
        const long id = child_id(child);
        if (id == 0) {
            *x = window.left;
            *y = window.top;
            *w = window.right - window.left;
            *h = window.bottom - window.top;
            return S_OK;
        }
        const auto snap = load();
        if (id < 1 || id > static_cast<long>(snap.items.size())) return E_INVALIDARG;
        const auto& item = snap.items[static_cast<std::size_t>(id - 1)];
        const UINT dpi = window_dpi(hwnd_);
        *x = window.left + pixels(item.x, dpi);
        *y = window.top + pixels(item.y, dpi);
        *w = pixels(item.w, dpi);
        *h = pixels(item.h, dpi);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accNavigate(long direction, VARIANT start, VARIANT* end) override {
        if (!end) return E_INVALIDARG;
        VariantInit(end);
        const auto snap = load();
        const long count = static_cast<long>(snap.items.size());
        const long id = child_id(start);
        long next = -1;
        if (direction == NAVDIR_FIRSTCHILD)
            next = count ? 1 : 0;
        else if (direction == NAVDIR_LASTCHILD)
            next = count;
        else if (direction == NAVDIR_NEXT && id >= 1 && id < count)
            next = id + 1;
        else if (direction == NAVDIR_PREVIOUS && id > 1 && id <= count)
            next = id - 1;
        if (next <= 0) return S_FALSE;
        end->vt = VT_I4;
        end->lVal = next;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accHitTest(long x, long y, VARIANT* child) override {
        if (!child) return E_INVALIDARG;
        VariantInit(child);
        RECT window{};
        if (!GetWindowRect(hwnd_, &window)) return E_FAIL;
        if (x < window.left || y < window.top || x >= window.right || y >= window.bottom) {
            child->vt = VT_EMPTY;
            return S_FALSE;
        }
        const UINT dpi = window_dpi(hwnd_);
        const int dx = static_cast<int>(dips(x - window.left, dpi));
        const int dy = static_cast<int>(dips(y - window.top, dpi));
        const auto snap = load();
        for (std::size_t i = 0; i < snap.items.size(); ++i) {
            const auto& item = snap.items[i];
            if (dx >= item.x && dy >= item.y && dx < item.x + item.w && dy < item.y + item.h) {
                child->vt = VT_I4;
                child->lVal = static_cast<long>(i + 1);
                return S_OK;
            }
        }
        child->vt = VT_I4;
        child->lVal = CHILDID_SELF;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accDoDefaultAction(VARIANT) override { return DISP_E_MEMBERNOTFOUND; }
    HRESULT STDMETHODCALLTYPE put_accName(VARIANT, BSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE put_accValue(VARIANT, BSTR) override { return E_NOTIMPL; }

    void replace(Snapshot next) {
        std::lock_guard<std::mutex> lock(mu_);
        snap_ = std::move(next);
    }

private:
    static long child_id(const VARIANT& child) {
        if (child.vt == VT_EMPTY || child.vt == VT_ERROR) return 0;
        if (child.vt == VT_I4) return child.lVal;
        return -1;
    }
    static HRESULT string_out(const std::wstring& text, BSTR* out) {
        *out = SysAllocString(text.c_str());
        return *out || text.empty() ? S_OK : E_OUTOFMEMORY;
    }
    static HRESULT empty_string(BSTR* out) {
        if (!out) return E_INVALIDARG;
        *out = nullptr;
        return S_FALSE;
    }
    // The child that holds the keyboard focus, or CHILDID_SELF when none is marked focused.
    static long focused_child(const Snapshot& snap) {
        for (std::size_t i = 0; i < snap.items.size(); ++i)
            if (snap.items[i].focused) return static_cast<long>(i + 1);
        return CHILDID_SELF;
    }
    Snapshot load() const {
        std::lock_guard<std::mutex> lock(mu_);
        return snap_;
    }

    HWND hwnd_;
    LONG refs_ = 1;
    mutable std::mutex mu_;
    Snapshot snap_;
};

std::mutex table_mu;
struct Row {
    HWND hwnd = nullptr;
    ClientAccessible* object = nullptr;
};
std::vector<Row> table;

ClientAccessible* find_locked(HWND hwnd) {
    for (const auto& row : table) {
        if (row.hwnd == hwnd) return row.object;
    }
    return nullptr;
}
}  // namespace

void access_publish(HWND hwnd, std::wstring name, long role, std::vector<AccessItem> items) {
    if (!hwnd) return;
    std::lock_guard<std::mutex> lock(table_mu);
    ClientAccessible* object = find_locked(hwnd);
    if (!object) {
        object = new ClientAccessible(hwnd);
        table.push_back({hwnd, object});
    }
    object->replace(Snapshot{std::move(name), role, std::move(items)});
}

void access_notify(HWND hwnd, DWORD event, std::size_t index) {
    if (hwnd) NotifyWinEvent(event, hwnd, OBJID_CLIENT, static_cast<LONG>(index + 1));
}

bool access_wm_getobject(HWND hwnd, WPARAM wp, LPARAM lp, LRESULT& result) {
    if (static_cast<LONG>(lp) != OBJID_CLIENT) return false;
    ClientAccessible* object = nullptr;
    {
        std::lock_guard<std::mutex> lock(table_mu);
        object = find_locked(hwnd);
    }
    if (!object) return false;
    using LresultFn = LRESULT(WINAPI*)(REFIID, WPARAM, LPUNKNOWN);
    static const LresultFn from_object = [] {
        HMODULE library = LoadLibraryW(L"oleacc.dll");
        return library ? function_cast<LresultFn>(GetProcAddress(library, "LresultFromObject")) : nullptr;
    }();
    if (!from_object) return false;
    result = from_object(IID_IAccessible, wp, object);
    return result != 0;
}
}  // namespace ui
