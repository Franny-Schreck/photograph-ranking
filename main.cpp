#include <cstdio>
#include <cstdarg>
#include <windows.h>
#include <strsafe.h>

using wchar = wchar_t;

struct MainWindowAttach
{
};

__declspec(noreturn) static void error(const wchar* format, ...)
{
	wchar buf[4096];

	va_list args;

	va_start(args, format);

	if (FAILED(StringCbVPrintfW(buf, sizeof(buf), format, args)))
	{
		const wchar FALLBACK_MSG[] = L"Could not format error message";

		memcpy(buf, FALLBACK_MSG, sizeof(FALLBACK_MSG));
	}
	
	MessageBoxW(nullptr, buf, L"An Error Occurred", MB_OK);

	exit(1);
}

static LRESULT main_window_fn(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
	MainWindowAttach* attach = reinterpret_cast<MainWindowAttach*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

	switch (msg)
	{
	case WM_CREATE:
	{
		const CREATESTRUCTW* init = reinterpret_cast<const CREATESTRUCTW*>(lparam);

		SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(init->lpCreateParams));

		break;
	}
	
	case WM_DESTROY:
	{
		PostQuitMessage(0);
		
		return 0;
	}
	}

	return DefWindowProcW(hwnd, msg, wparam, lparam);
}

int WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
	const wchar* cls_name = L"fotograding-main-window";
	
	const HINSTANCE hinst = GetModuleHandleW(nullptr);

	const HCURSOR default_cursor = LoadCursorW(nullptr, reinterpret_cast<const wchar*>(IDC_ARROW));

	WNDCLASSEXW cls{};
	cls.cbSize = sizeof(cls);
	cls.style = 0;
	cls.lpfnWndProc = &main_window_fn;
	cls.cbClsExtra = 0;
	cls.cbWndExtra = 0;
	cls.hInstance = hinst;
	cls.hIcon = nullptr;
	cls.hCursor = default_cursor;
	cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BACKGROUND + 1);
	cls.lpszMenuName = nullptr;
	cls.lpszClassName = cls_name;
	cls.hIconSm = nullptr;

	const ATOM cls_atom = RegisterClassExW(&cls);
	
	if (cls_atom == 0)
		error(L"RegisterClassExW failed (0x%X)", GetLastError());

	MSG msg;

	MainWindowAttach attach{};

	const HWND wnd = CreateWindowExW(
		0,
		cls_name,
		L"Fotograding",
		WS_VISIBLE | WS_OVERLAPPEDWINDOW,
		CW_USEDEFAULT, CW_USEDEFAULT,
		CW_USEDEFAULT, CW_USEDEFAULT,
		nullptr,
		nullptr,
		hinst,
		&attach
	);

	if (wnd == nullptr)
		error(L"CreateWindowExW failed (0x%X)", GetLastError());

	while (true)
	{
		const int quit = GetMessageW(&msg, nullptr, 0, 0);
		
		if (quit == 0)
			break;

		if (quit == -1)
			error(L"GetMessageW failed (0x%X)", GetLastError());

		(void) TranslateMessage(&msg);

		(void) DispatchMessageW(&msg);
	}

	error(L"Success!");
}

