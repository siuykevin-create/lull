#include "access.h"

class Access final : public IAccessible {
public:
    HWND window = nullptr;
    AccessSource *source = nullptr;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
        if (!out) return E_POINTER;
        if (id != __uuidof(IUnknown) && id != __uuidof(IDispatch) && id != __uuidof(IAccessible)) { *out = nullptr; return E_NOINTERFACE; }
        *out = this;
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }            // there is one, for as long as the app runs
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT *n) override { if (n) *n = 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT, LCID, ITypeInfo **) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR *, UINT, LCID, DISPID *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Invoke(DISPID, REFIID, LCID, WORD, DISPPARAMS *, VARIANT *, EXCEPINFO *, UINT *) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE get_accParent(IDispatch **out) override {
        if (!out) return E_INVALIDARG;
        *out = nullptr;
        return source ? AccessibleObjectFromWindow(window, DWORD(OBJID_WINDOW), __uuidof(IDispatch), reinterpret_cast<void **>(out)) : CO_E_OBJNOTCONNECTED;
    }
    HRESULT STDMETHODCALLTYPE get_accChildCount(long *n) override {
        if (!n) return E_INVALIDARG;
        *n = source ? source->partCount() : 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accChild(VARIANT, IDispatch **out) override { if (out) *out = nullptr; return S_FALSE; }
    HRESULT STDMETHODCALLTYPE get_accName(VARIANT v, BSTR *out) override { return text(v, out, &AccessPart::name, L"Lull"); }
    HRESULT STDMETHODCALLTYPE get_accValue(VARIANT v, BSTR *out) override { return text(v, out, &AccessPart::value, nullptr); }
    HRESULT STDMETHODCALLTYPE get_accDescription(VARIANT, BSTR *out) override { return none(out); }
    HRESULT STDMETHODCALLTYPE get_accRole(VARIANT v, VARIANT *out) override {
        int id;
        if (!out || !find(v, id)) return E_INVALIDARG;
        out->vt = VT_I4;
        out->lVal = id ? source->part(id).role : ROLE_SYSTEM_CLIENT;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accState(VARIANT v, VARIANT *out) override {
        int id;
        if (!out || !find(v, id)) return E_INVALIDARG;
        out->vt = VT_I4;
        out->lVal = id ? source->part(id).state : STATE_SYSTEM_FOCUSABLE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accHelp(VARIANT, BSTR *out) override { return none(out); }
    HRESULT STDMETHODCALLTYPE get_accHelpTopic(BSTR *out, VARIANT, long *) override { return none(out); }
    HRESULT STDMETHODCALLTYPE get_accKeyboardShortcut(VARIANT, BSTR *out) override { return none(out); }
    HRESULT STDMETHODCALLTYPE get_accFocus(VARIANT *out) override {
        if (!out) return E_INVALIDARG;
        if (!source || GetForegroundWindow() != window) { out->vt = VT_EMPTY; return S_FALSE; }
        out->vt = VT_I4;
        out->lVal = source->focusedPart();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_accSelection(VARIANT *out) override { if (out) out->vt = VT_EMPTY; return S_FALSE; }
    HRESULT STDMETHODCALLTYPE get_accDefaultAction(VARIANT v, BSTR *out) override { return text(v, out, &AccessPart::action, nullptr); }
    HRESULT STDMETHODCALLTYPE accSelect(long how, VARIANT v) override {
        int id;
        if (!find(v, id)) return E_INVALIDARG;
        if (id && (how & SELFLAG_TAKEFOCUS)) source->focusPart(id);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accLocation(long *x, long *y, long *w, long *h, VARIANT v) override {
        int id;
        if (!x || !y || !w || !h || !find(v, id)) return E_INVALIDARG;
        RECT r;
        if (id) r = source->part(id).place; else GetWindowRect(window, &r);
        *x = r.left; *y = r.top; *w = r.right - r.left; *h = r.bottom - r.top;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accNavigate(long way, VARIANT v, VARIANT *out) override {
        int id;
        if (!out || !find(v, id)) return E_INVALIDARG;
        const int count = source->partCount();
        int to = 0;
        if (way == NAVDIR_FIRSTCHILD && !id) to = 1;
        else if (way == NAVDIR_LASTCHILD && !id) to = count;
        else if (way == NAVDIR_NEXT && id) to = id + 1;
        else if (way == NAVDIR_PREVIOUS && id) to = id - 1;
        if (to < 1 || to > count) { out->vt = VT_EMPTY; return S_FALSE; }
        out->vt = VT_I4;
        out->lVal = to;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accHitTest(long x, long y, VARIANT *out) override {
        if (!out) return E_INVALIDARG;
        RECT r;
        if (!source || !GetWindowRect(window, &r) || !PtInRect(&r, {x, y})) { out->vt = VT_EMPTY; return S_FALSE; }
        out->vt = VT_I4;
        out->lVal = source->partAt({x, y});
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE accDoDefaultAction(VARIANT v) override {
        int id;
        if (!find(v, id) || !id) return E_INVALIDARG;
        source->pressPart(id);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE put_accName(VARIANT, BSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE put_accValue(VARIANT v, BSTR to) override {
        int id;
        if (!to || !find(v, id) || !id || source->part(id).role != ROLE_SYSTEM_SLIDER) return E_INVALIDARG;
        source->setPart(id, float(_wtof(to)) / 100);
        return S_OK;
    }

private:
    bool find(const VARIANT &v, int &id) const {
        if (!source || v.vt != VT_I4 || v.lVal < 0 || v.lVal > source->partCount()) return false;
        id = int(v.lVal);
        return true;
    }
    static HRESULT none(BSTR *out) { if (out) *out = nullptr; return S_FALSE; }
    HRESULT text(const VARIANT &v, BSTR *out, std::wstring AccessPart::*which, const wchar_t *own) const {
        int id;
        if (!out || !find(v, id)) return E_INVALIDARG;
        const std::wstring s = id ? source->part(id).*which : std::wstring(own ? own : L"");
        *out = s.empty() ? nullptr : SysAllocString(s.c_str());
        return *out ? S_OK : S_FALSE;
    }
};

static Access access;
IAccessible *accessFor(HWND window, AccessSource *source) { access.window = window; access.source = source; return &access; }
void accessGone() { access.source = nullptr; }
