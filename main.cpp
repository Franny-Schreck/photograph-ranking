#include <utility>

#include <cstdio>
#include <cstdarg>

#include <windows.h>
#include <strsafe.h>
#include <gdiplus.h>

#pragma comment(lib, "Gdiplus.lib")

using wchar = wchar_t;

struct MainWindowAttach
{
	Gdiplus::Image* active_image;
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

static Gdiplus::Image* open_image(const wchar* path) noexcept
{
	Gdiplus::Image* const image = Gdiplus::Image::FromFile(path);

	if (FAILED(image->GetLastStatus()))
		error(L"Could not create GDI+ image (0x%X)", image->GetLastStatus());

	const UINT item_size = image->GetPropertyItemSize(PropertyTagOrientation);

	Gdiplus::PropertyItem* const item = static_cast<Gdiplus::PropertyItem*>(malloc(item_size));

	const Gdiplus::Status item_status = image->GetPropertyItem(PropertyTagOrientation, item_size, item);

	if (FAILED(item_status))
		error(L"GetPropertyItem failed (0x%X)", item_status);

	const uint8_t orientation = *static_cast<const uint8_t*>(item->value);

	Gdiplus::RotateFlipType transform;

	switch (orientation)
	{
	case 1:
		transform = Gdiplus::RotateFlipType::RotateNoneFlipNone;
		break;

	case 2:
		transform = Gdiplus::RotateFlipType::RotateNoneFlipX;
		break;

	case 3:
		transform = Gdiplus::RotateFlipType::RotateNoneFlipXY;
		break;

	case 4:
		transform = Gdiplus::RotateFlipType::RotateNoneFlipY;
		break;

	case 5:
		transform = Gdiplus::RotateFlipType::Rotate90FlipX;
		break;

	case 6:
		transform = Gdiplus::RotateFlipType::Rotate90FlipNone;
		break;

	case 7:
		transform = Gdiplus::RotateFlipType::Rotate90FlipY;
		break;

	case 8:
		transform = Gdiplus::RotateFlipType::Rotate90FlipXY;
		break;

	default:
		error(L"Unexpected image orientation value %u (Expected 1 to 8)", orientation);
	}

	free(item);
	
	image->RotateFlip(transform);

	return image;
}

static void show_image(Gdiplus::Image* image, uint32_t max_width, uint32_t max_height) noexcept
{
	
}

static void gdi_debug_fn(Gdiplus::DebugEventLevel level, char* message) noexcept
{
	error(L"A GDI+ %s occurred: %S", message, level == Gdiplus::DebugEventLevelWarning ? L"warning" : L"error");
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

	case WM_PAINT:
	{
		RECT window_rect;

		if (!GetWindowRect(hwnd, &window_rect))
			error(L"GetWindowRect failed (0x%X)", GetLastError());

		InvalidateRect(hwnd, nullptr, false);

		PAINTSTRUCT ps;

		HDC hdc = BeginPaint(hwnd, &ps);

		if (hdc == nullptr)
			error(L"BeginPaint failed (0x%X)", GetLastError());

		Gdiplus::Graphics graphics{ hdc };
		
		if (FAILED(graphics.GetLastStatus()))
			error(L"Failed to create GDI+ graphics object (0x%X)", graphics.GetLastStatus());

		Gdiplus::Rect dest_rect{ 0, 0, window_rect.right - window_rect.left, window_rect.bottom - window_rect.top };

		graphics.DrawImage(attach->active_image, dest_rect, 0, 0, attach->active_image->GetWidth(), attach->active_image->GetHeight(), Gdiplus::Unit::UnitPixel, nullptr, nullptr, nullptr);

		EndPaint(hwnd, &ps);

		return 0;
	}
	}

	return DefWindowProcW(hwnd, msg, wparam, lparam);
}

int WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
	const wchar* cls_name = L"fotograding-main-window";
	
	const wchar* command_line = GetCommandLineW();

	int argc;

	wchar** argv = CommandLineToArgvW(command_line, &argc);

	if (argv == nullptr)
		error(L"CommandLineToArgvW failed (0x%X)", GetLastError());

	if (argc != 2)
		error(L"Usage: %s <image-file-name>", argv[0]);

	ULONG_PTR gdi_token;

	Gdiplus::GdiplusStartupInput gdi_startup_info;
	gdi_startup_info.GdiplusVersion = 1;
	gdi_startup_info.DebugEventCallback = &gdi_debug_fn;
	gdi_startup_info.SuppressBackgroundThread = false;
	gdi_startup_info.SuppressExternalCodecs = false;
	
	const Gdiplus::Status startup_status = Gdiplus::GdiplusStartup(&gdi_token, &gdi_startup_info, nullptr);
	
	if (FAILED(startup_status))
		error(L"GdiplusStartup failed (0x%X)", startup_status);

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

	MainWindowAttach attach{ open_image(argv[1]) };
	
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

