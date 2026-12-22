// rackbridge VST3: a plain editor window built from the plug-in's own parameter list.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "rbvst_editor.h"

#ifndef _WIN32

namespace rbvst {
Steinberg::IPlugView* createEditor(Steinberg::Vst::EditController*, const char*, const char*) { return nullptr; }
}  // namespace rbvst

#else

#include "public.sdk/source/common/pluginview.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace rbvst {
namespace {

// Colours of the d0pe.labs panels.
const COLORREF kBg = RGB(27, 29, 33);
const COLORREF kText = RGB(226, 228, 232);
const COLORREF kDimText = RGB(150, 155, 165);
const COLORREF kAccent = RGB(201, 86, 44);

const wchar_t* kClassName = L"rackbridgeEditor";
constexpr UINT_PTR kTimerId = 1;
constexpr UINT kTimerMs = 100;
constexpr int kSliderSteps = 1000;

// Layout in 96-dpi pixels.
constexpr int kWidth = 380, kMargin = 14, kTitleH = 26, kHelpH = 40, kRowH = 30;
constexpr int kLabelW = 110, kCtlX = kMargin + kLabelW + 8, kCtlW = kWidth - kCtlX - kMargin;
constexpr int kValueW = 70;

int g_classRefs = 0;

HINSTANCE moduleInstance() {
	HMODULE m = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
	                   reinterpret_cast<LPCWSTR>(&moduleInstance), &m);
	return m;
}

UINT systemDpi() {
	using Fn = UINT(WINAPI*)();
	if (HMODULE u = GetModuleHandleW(L"user32.dll"))
		if (auto f = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(u, "GetDpiForSystem")))) return f();
	HDC dc = GetDC(nullptr);
	const UINT dpi = UINT(GetDeviceCaps(dc, LOGPIXELSX));
	ReleaseDC(nullptr, dc);
	return dpi ? dpi : 96;
}

std::wstring widen(const char* s) {
	if (!s || !*s) return {};
	const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
	std::wstring w(size_t(n > 0 ? n - 1 : 0), L'\0');
	if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
	return w;
}

std::wstring fromString128(const TChar* s) { return std::wstring(reinterpret_cast<const wchar_t*>(s)); }

class Editor : public CPluginView {
public:
	Editor(EditController* c, const char* title, const char* help)
	    : controller_(c), title_(widen(title)), help_(widen(help)), dpi_(systemDpi()) {
		controller_->addRef();
		collectRows();
		ViewRect r(0, 0, px(kWidth), px(contentHeight()));
		setRect(r);
	}
	~Editor() override { controller_->release(); }

	tresult PLUGIN_API isPlatformTypeSupported(FIDString type) SMTG_OVERRIDE {
		return std::strcmp(type, kPlatformTypeHWND) == 0 ? kResultTrue : kResultFalse;
	}

	void attachedToParent() SMTG_OVERRIDE { create(static_cast<HWND>(systemWindow)); }
	void removedFromParent() SMTG_OVERRIDE { destroy(); }

private:
	enum Kind { kList, kSlider, kReadOnly };
	struct Row {
		ParamID id;
		Kind kind;
		int32 steps;
		std::wstring label, units;
		HWND control = nullptr;  // combobox or trackbar (none for read-only)
		HWND value = nullptr;    // the value text (slider, read-only)
		double shown = -1;
	};

	int px(int v) const { return MulDiv(v, int(dpi_), 96); }
	int contentHeight() const { return kMargin + kTitleH + kHelpH + int(rows_.size()) * kRowH + kMargin; }

	void collectRows() {
		const int32 n = controller_->getParameterCount();
		for (int32 i = 0; i < n; i++) {
			ParameterInfo info{};
			if (controller_->getParameterInfo(i, info) != kResultOk) continue;
			if (info.flags & ParameterInfo::kIsHidden) continue;
			Row r;
			r.id = info.id;
			r.steps = info.stepCount;
			r.label = fromString128(info.title);
			r.units = fromString128(info.units);
			if (info.flags & ParameterInfo::kIsReadOnly)
				r.kind = kReadOnly;
			else if (info.stepCount > 0 && info.stepCount <= 64)
				r.kind = kList;
			else
				r.kind = kSlider;
			rows_.push_back(r);
		}
	}

	std::wstring valueText(const Row& r, double norm) const {
		String128 s{};
		controller_->getParamStringByValue(r.id, norm, s);
		std::wstring t = fromString128(s);
		// The plug-ins' value strings carry their unit already ("1.5 ms"); add it only when not.
		if (!r.units.empty() && !t.empty() && (t[0] == L'-' || t[0] == L'+' || iswdigit(t[0])) &&
		    t.find(r.units) == std::wstring::npos)
			t += L" " + r.units;
		return t;
	}

	static ATOM registerClass() {
		WNDCLASSEXW wc{};
		wc.cbSize = sizeof wc;
		wc.lpfnWndProc = &Editor::wndProc;
		wc.hInstance = moduleInstance();
		wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
		wc.lpszClassName = kClassName;
		return RegisterClassExW(&wc);
	}

	HFONT makeFont(int points, int weight) const {
		return CreateFontW(-MulDiv(points, int(dpi_), 72), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
		                   OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
	}

	HWND child(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, HFONT font) {
		HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, px(x), px(y), px(w), px(h), hwnd_,
		                         nullptr, moduleInstance(), nullptr);
		SendMessageW(c, WM_SETFONT, WPARAM(font), FALSE);
		return c;
	}

	void create(HWND parent) {
		if (!parent || hwnd_) return;
		if (g_classRefs++ == 0) {
			INITCOMMONCONTROLSEX icc{sizeof icc, ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
			InitCommonControlsEx(&icc);
			registerClass();
		}
		bg_ = CreateSolidBrush(kBg);
		font_ = makeFont(9, FW_NORMAL);
		titleFont_ = makeFont(12, FW_SEMIBOLD);
		hwnd_ = CreateWindowExW(0, kClassName, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, px(kWidth),
		                        px(contentHeight()), parent, nullptr, moduleInstance(), this);
		if (!hwnd_) return;

		titleLabel_ = child(L"STATIC", title_.c_str(), SS_LEFT, kMargin, kMargin, kWidth - 2 * kMargin, kTitleH,
		                    titleFont_);
		helpLabel_ = child(L"STATIC", help_.c_str(), SS_LEFT, kMargin, kMargin + kTitleH, kWidth - 2 * kMargin,
		                   kHelpH - 6, font_);
		int y = kMargin + kTitleH + kHelpH;
		for (Row& r : rows_) {
			child(L"STATIC", r.label.c_str(), SS_LEFT | SS_CENTERIMAGE, kMargin, y, kLabelW, kRowH - 6, font_);
			const double v = controller_->getParamNormalized(r.id);
			switch (r.kind) {
				case kList: {
					r.control = child(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, kCtlX, y + 1,
					                  kCtlW, 300, font_);
					for (int32 i = 0; i <= r.steps; i++)
						SendMessageW(r.control, CB_ADDSTRING, 0,
						             LPARAM(valueText(Row{r.id, kList, r.steps, {}, {}}, double(i) / r.steps).c_str()));
					break;
				}
				case kSlider:
					r.control = child(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, kCtlX - 4, y,
					                  kCtlW - kValueW, kRowH - 6, font_);
					SendMessageW(r.control, TBM_SETRANGE, FALSE, MAKELPARAM(0, kSliderSteps));
					SendMessageW(r.control, TBM_SETPAGESIZE, 0, kSliderSteps / 10);
					r.value = child(L"STATIC", L"", SS_RIGHT | SS_CENTERIMAGE, kCtlX + kCtlW - kValueW, y, kValueW,
					                kRowH - 6, font_);
					break;
				case kReadOnly:
					r.value = child(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, kCtlX, y, kCtlW, kRowH - 6, font_);
					break;
			}
			show(r, v);
			y += kRowH;
		}
		SetTimer(hwnd_, kTimerId, kTimerMs, nullptr);
	}

	void destroy() {
		if (hwnd_) {
			KillTimer(hwnd_, kTimerId);
			SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
			DestroyWindow(hwnd_);
			hwnd_ = nullptr;
			if (--g_classRefs == 0) UnregisterClassW(kClassName, moduleInstance());
		}
		for (Row& r : rows_) r.control = r.value = nullptr, r.shown = -1;
		if (font_) DeleteObject(font_), font_ = nullptr;
		if (titleFont_) DeleteObject(titleFont_), titleFont_ = nullptr;
		if (bg_) DeleteObject(bg_), bg_ = nullptr;
	}

	void show(Row& r, double v) {
		r.shown = v;
		if (r.kind == kList && r.control) {
			if (!SendMessageW(r.control, CB_GETDROPPEDSTATE, 0, 0))
				SendMessageW(r.control, CB_SETCURSEL, WPARAM(std::lround(v * r.steps)), 0);
		} else if (r.kind == kSlider && r.control && dragging_ != r.id) {
			SendMessageW(r.control, TBM_SETPOS, TRUE, LPARAM(std::lround(v * kSliderSteps)));
		}
		if (r.value) SetWindowTextW(r.value, valueText(r, v).c_str());
	}

	void refresh() {
		for (Row& r : rows_) {
			const double v = controller_->getParamNormalized(r.id);
			if (v != r.shown) show(r, v);
		}
	}

	Row* rowOf(HWND control) {
		for (Row& r : rows_)
			if (r.control == control) return &r;
		return nullptr;
	}

	void edit(Row& r, double v, bool begin, bool end) {
		if (begin) controller_->beginEdit(r.id);
		controller_->setParamNormalized(r.id, v);
		controller_->performEdit(r.id, controller_->getParamNormalized(r.id));
		if (end) controller_->endEdit(r.id);
		show(r, controller_->getParamNormalized(r.id));
	}

	LRESULT handle(UINT msg, WPARAM wp, LPARAM lp) {
		switch (msg) {
			case WM_TIMER:
				if (wp == kTimerId) refresh();
				return 0;
			case WM_COMMAND:
				if (HIWORD(wp) == CBN_SELCHANGE)
					if (Row* r = rowOf(HWND(lp))) {
						const LRESULT sel = SendMessageW(r->control, CB_GETCURSEL, 0, 0);
						if (sel >= 0) edit(*r, double(sel) / r->steps, true, true);
					}
				return 0;
			case WM_HSCROLL:
				if (Row* r = rowOf(HWND(lp))) {
					const int code = LOWORD(wp);
					const double v = double(SendMessageW(r->control, TBM_GETPOS, 0, 0)) / kSliderSteps;
					if (code == TB_ENDTRACK) {
						if (dragging_ == r->id) edit(*r, v, false, true), dragging_ = kNoParamId;
					} else {
						const bool begin = dragging_ != r->id;
						if (begin && dragging_ != kNoParamId) controller_->endEdit(dragging_);
						dragging_ = r->id;
						edit(*r, v, begin, false);
					}
				}
				return 0;
			case WM_CTLCOLORSTATIC: {
				HDC dc = HDC(wp);
				const HWND c = HWND(lp);
				SetBkColor(dc, kBg);
				SetTextColor(dc, c == titleLabel_ ? kAccent : c == helpLabel_ ? kDimText : kText);
				return LRESULT(bg_);
			}
			case WM_ERASEBKGND: {
				RECT rc;
				GetClientRect(hwnd_, &rc);
				FillRect(HDC(wp), &rc, bg_);
				return 1;
			}
		}
		return DefWindowProcW(hwnd_, msg, wp, lp);
	}

	static LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
		if (msg == WM_NCCREATE) {
			auto* e = static_cast<Editor*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
			SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(e));
			e->hwnd_ = h;
		}
		if (auto* e = reinterpret_cast<Editor*>(GetWindowLongPtrW(h, GWLP_USERDATA))) return e->handle(msg, wp, lp);
		return DefWindowProcW(h, msg, wp, lp);
	}

	EditController* controller_;
	std::wstring title_, help_;
	UINT dpi_;
	std::vector<Row> rows_;
	HWND hwnd_ = nullptr, titleLabel_ = nullptr, helpLabel_ = nullptr;
	HFONT font_ = nullptr, titleFont_ = nullptr;
	HBRUSH bg_ = nullptr;
	ParamID dragging_ = kNoParamId;
};

}  // namespace

IPlugView* createEditor(EditController* controller, const char* title, const char* help) {
	return new Editor(controller, title, help);
}

}  // namespace rbvst

#endif
