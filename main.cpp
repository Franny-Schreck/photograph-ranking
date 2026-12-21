#include <utility>

#include <cstdio>
#include <cstdarg>

#include <windows.h>
#include <strsafe.h>
#include <gdiplus.h>

#pragma comment(lib, "Gdiplus.lib")

using wchar = wchar_t;

struct DirectoryInfo
{
	uint32_t current_index;

	uint32_t filename_count;

	uint32_t* filename_offsets;

	wchar* filename_data;

	uint32_t directory_path_length;

	wchar directory_path[8192];
};

struct MainWindowAttach
{
	Gdiplus::Image* active_image;

	HBRUSH background_colour;

	bool is_fullscreen;

	WINDOWPLACEMENT prev_windowed_placement;

	
	DirectoryInfo directory_info;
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

static void gdi_debug_fn(Gdiplus::DebugEventLevel level, char* message) noexcept
{
	error(L"A GDI+ %s occurred: %S", message, level == Gdiplus::DebugEventLevelWarning ? L"warning" : L"error");
}



static bool has_file_extension(const wchar* filename, size_t filename_length, const wchar* extension) noexcept
{
	size_t extension_length = wcslen(extension);
 
	if (filename_length <= extension_length)
		return false;

	if (filename[filename_length - extension_length - 1] != '.')
		return false;
 
	for (size_t i = 0; i != extension_length; ++i)
	{
		wchar a = filename[i + filename_length - extension_length];
		wchar b = extension[i];
	
		if (a >= L'A' && a <= 'Z')
			a -= static_cast<wchar>(L'A' - L'a');

		if (b >= L'A' && b <= 'Z')
			b -= static_cast<wchar>(L'A' - L'a');
 
		if (a != b)
			return false;
	}

	return true;
}

static void init_directory_info(const wchar* path, DirectoryInfo* out) noexcept
{
	static constexpr uint32_t PATH_BUF_SIZE = sizeof(out->directory_path) / sizeof(out->directory_path[0]);

	wchar* filename = nullptr;

	const uint32_t path_length = GetFullPathNameW(path, PATH_BUF_SIZE, out->directory_path, &filename);

	if (path_length == 0)
		error(L"GetFullPathNameW failed (0x%X)", GetLastError());

	if (path_length > PATH_BUF_SIZE)
		error(L"Expanded directory path is too long");

	wchar initial_filename_buf[MAX_PATH + 1];

	uint32_t initial_filename_length = 0;

	const LONG path_attributes = GetFileAttributesW(out->directory_path);

	if (path_attributes == INVALID_FILE_ATTRIBUTES)
		error(L"GetFileAttributesW failed (0x%X)", GetLastError());

	if ((path_attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
		filename = nullptr;

	if (filename != nullptr)
	{
		initial_filename_length = static_cast<uint32_t>(out->directory_path + path_length - filename + 1);

		if (initial_filename_length > sizeof(initial_filename_buf) / sizeof(initial_filename_buf[0]))
			error(L"Selected filename is too long");

		memcpy(initial_filename_buf, filename, initial_filename_length * sizeof(initial_filename_buf[0]));
	}

	wchar* end = filename != nullptr ? filename : out->directory_path + path_length;

	if (end + 3 > out->directory_path + PATH_BUF_SIZE)
		error(L"Expanded directory path is too long");

	if (end != out->directory_path && end[-1] == '\\')
		end -= 1;

	end[0] = '\\';
	end[1] = '*';
	end[2] = '\0';

	const uint32_t directory_path_length = static_cast<uint32_t>(end + 1 - out->directory_path);

	WIN32_FIND_DATAW curr;

	const HANDLE handle = FindFirstFileExW(out->directory_path, FindExInfoBasic, &curr, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);

	out->directory_path[directory_path_length] = L'\0';

	if (handle == INVALID_HANDLE_VALUE)
	{
		if (GetLastError() != ERROR_NO_MORE_FILES)
			error(L"FindFirstFileExW failed (0x%X)", GetLastError());

		out->current_index = 0;
		out->filename_count = 0;
		out->filename_offsets = nullptr;
		out->filename_data = nullptr;
		out->directory_path_length = directory_path_length;

		return;
	}

	uint32_t offsets_reserve = 512;
	uint32_t offsets_used = 0;

	uint32_t* offsets = static_cast<uint32_t*>(malloc(offsets_reserve * sizeof(*offsets)));

	uint32_t data_reserve = 4096;
	uint32_t data_used = 0;

	wchar* data = static_cast<wchar*>(malloc(data_reserve * sizeof(*data)));

	uint32_t index = 0;

	bool needs_index = initial_filename_length != 0;

	while (true)
	{
		if ((curr.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE)) != 0)
			goto NEXT;

		const size_t name_length = wcslen(curr.cFileName);

		if (!has_file_extension(curr.cFileName, name_length, L"png")
		 && !has_file_extension(curr.cFileName, name_length, L"jpg")
		 && !has_file_extension(curr.cFileName, name_length, L"jpeg")
		 && !has_file_extension(curr.cFileName, name_length, L"raw")
		 && !has_file_extension(curr.cFileName, name_length, L"bmp")
		) {
			goto NEXT;
		}

		if (needs_index && memcmp(curr.cFileName, initial_filename_buf, initial_filename_length * sizeof(initial_filename_buf[0])) == 0)
		{
			needs_index = false;

			index = offsets_used;
		}

		if (offsets_used + 1 > offsets_reserve)
		{
			offsets_reserve *= 2;

			offsets = static_cast<uint32_t*>(realloc(offsets, offsets_reserve * sizeof(*offsets)));
		}

		offsets[offsets_used] = data_used;
		offsets_used += 1;

		while (data_used + name_length + 1 > data_reserve)
		{
			data_reserve *= 2;

			data = static_cast<wchar*>(realloc(data, data_reserve * sizeof(*data)));
		}

		memcpy(data + data_used, curr.cFileName, (name_length + 1) * sizeof(data[0]));

		data_used += static_cast<uint32_t>(name_length + 1);

	NEXT:

		if (!FindNextFileW(handle, &curr))
		{
			if (GetLastError() != ERROR_NO_MORE_FILES)
				error(L"FindNextFileW failed (0x%X)", GetLastError());

			break;
		}
	}

	if (!FindClose(handle))
		error(L"FindClose failed (0x%X)", GetLastError());

	out->current_index = index;
	out->filename_count = offsets_used;
	out->filename_offsets = offsets;
	out->filename_data = data;
	out->directory_path_length = directory_path_length;
}

static void full_path_at_current_index(DirectoryInfo* info, wchar* buf, size_t buf_count) noexcept
{
	const uint32_t offset = info->filename_offsets[info->current_index];

	const wchar* const filename = info->filename_data + offset;

	const size_t filename_length = wcslen(filename);

	if (info->directory_path_length + filename_length + 1 > buf_count)
		error(L"Full path to file is too long");

	memcpy(buf, info->directory_path, info->directory_path_length * sizeof(info->directory_path[0]));

	memcpy(buf + info->directory_path_length, filename, filename_length * sizeof(filename[0]));

	buf[info->directory_path_length + filename_length] = '\0';
}



static Gdiplus::Image* open_image(const wchar* path) noexcept
{
	Gdiplus::Image* const image = Gdiplus::Image::FromFile(path);

	const Gdiplus::Status image_status = image->GetLastStatus();

	if (image_status != Gdiplus::Status::Ok)
		error(L"Could not create GDI+ image (0x%X)", image_status);

	const UINT item_size = image->GetPropertyItemSize(PropertyTagOrientation);

	if (item_size == 0)
		return image;

	char item_buf[128];

	if (item_size > sizeof(item_buf))
		error(L"Expected orientation metadata size to be no larger than %u bytes but got %u bytes", sizeof(item_buf), item_size);

	Gdiplus::PropertyItem* const item = reinterpret_cast<Gdiplus::PropertyItem*>(&item_buf);

	const Gdiplus::Status item_status = image->GetPropertyItem(PropertyTagOrientation, item_size, item);

	if (item_status != Gdiplus::Status::Ok)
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

	image->RotateFlip(transform);

	return image;
}

static Gdiplus::Image* open_image_at_current_index(DirectoryInfo* info) noexcept
{
	wchar full_path[8192];

	full_path_at_current_index(info, full_path, sizeof(full_path) / sizeof(full_path[0]));

	return open_image(full_path);
}



static void set_window_title_to_current_index(HWND hwnd, DirectoryInfo* info) noexcept
{
	wchar title[512];

	static constexpr const wchar TITLE_BASE[] = L"Fotograding - ";

	static constexpr size_t TITLE_BASE_LENGTH = (sizeof(TITLE_BASE) - 1) / sizeof(TITLE_BASE[0]);

	memcpy(title, TITLE_BASE, TITLE_BASE_LENGTH * sizeof(TITLE_BASE[0]));

	if (info->filename_count != 0)
	{
		const uint32_t offset = info->filename_offsets[info->current_index];

		const wchar* const filename = info->filename_data + offset;

		const size_t filename_length = wcslen(filename);

		if (TITLE_BASE_LENGTH + filename_length + 1 > sizeof(title) / sizeof(title[0]))
			error(L"Window title too long");

		memcpy(title + TITLE_BASE_LENGTH, filename, filename_length * sizeof(filename[0]));

		title[TITLE_BASE_LENGTH + filename_length] = L'\0';
	}
	else
	{
		static constexpr const wchar TITLE_NO_SELECTION[] = L"no image selected";

		static constexpr size_t TITLE_NO_SELECTION_LENGTH = (sizeof(TITLE_NO_SELECTION) - 1) / sizeof(TITLE_NO_SELECTION[0]);

		memcpy(title + TITLE_BASE_LENGTH, TITLE_NO_SELECTION, TITLE_NO_SELECTION_LENGTH * sizeof(TITLE_NO_SELECTION[0]));

		title[TITLE_BASE_LENGTH + TITLE_NO_SELECTION_LENGTH] = L'\0';
	}

	if (!SetWindowTextW(hwnd, title))
		error(L"SetWindowTextW failed (0x%X)", GetLastError());
}



static LRESULT main_window_fn(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
	MainWindowAttach* const attach = reinterpret_cast<MainWindowAttach*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

	switch (msg)
	{
	case WM_CREATE:
	{
		const CREATESTRUCTW* const init = reinterpret_cast<const CREATESTRUCTW*>(lparam);

		SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(init->lpCreateParams));

		break;
	}
	
	case WM_DESTROY:
	{
		PostQuitMessage(0);
		
		return 0;
	}

	case WM_SIZE:
	{
		InvalidateRect(hwnd, nullptr, false);

		return 0;
	}

	case WM_KEYDOWN:
	{
		if (wparam == VK_LEFT || wparam == VK_RIGHT)
		{	
			const int32_t delta = wparam == VK_LEFT ? -1 : 1;

			const int32_t new_index = static_cast<int32_t>(attach->directory_info.current_index) + delta;

			// Limit scrolling to the start and end of the directory.
			if (attach->directory_info.filename_count == 0 || new_index < 0 || static_cast<uint32_t>(new_index) >= attach->directory_info.filename_count)
				return 0;

			attach->directory_info.current_index = static_cast<uint32_t>(new_index);

			if (attach->active_image != nullptr)
			{
				attach->active_image->~Image();
				attach->active_image = nullptr;
			}

			attach->active_image = open_image_at_current_index(&attach->directory_info);

			set_window_title_to_current_index(hwnd, &attach->directory_info);

			InvalidateRect(hwnd, nullptr, false);
		}
		else if (wparam == 'F' || (wparam == VK_ESCAPE && attach->is_fullscreen))
		{
			// Handle windowed / fullscreen transitions.

			const LONG prev_style = GetWindowLongW(hwnd, GWL_STYLE);

			if (attach->is_fullscreen)
			{
				SetWindowLongW(hwnd, GWL_STYLE, prev_style | WS_OVERLAPPEDWINDOW);

				if (!SetWindowPlacement(hwnd, &attach->prev_windowed_placement))
					error(L"SetWindowPlacement failed (0x%X)", GetLastError());

				if (!SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED))
					error(L"SetWindowPos (fullscreen) failed (0x%X)", GetLastError());
			}
			else
			{
				if (!GetWindowPlacement(hwnd, &attach->prev_windowed_placement))
					error(L"GetWindowPlacement failed (0x%X)", GetLastError());

				const HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);

				MONITORINFO monitor_info{};
				monitor_info.cbSize = sizeof(monitor_info);

				if (!GetMonitorInfoW(monitor, &monitor_info))
					error(L"GetMonitorInfoW failed (0x%X)", GetLastError());

				SetWindowLongW(hwnd, GWL_STYLE, prev_style & ~WS_OVERLAPPEDWINDOW);

				const int32_t left = monitor_info.rcMonitor.left;
				const int32_t top = monitor_info.rcMonitor.top;

				const int32_t width = monitor_info.rcMonitor.right - left;
				const int32_t height = monitor_info.rcMonitor.bottom - top;

				if (!SetWindowPos(hwnd, HWND_TOP, left, top, width, height, SWP_NOOWNERZORDER | SWP_FRAMECHANGED))
					error(L"SetWindowPos (fullscreen) failed (0x%X)", GetLastError());
			}

			attach->is_fullscreen = !attach->is_fullscreen;
		}

		return 0;
	}

	case WM_PAINT:
	{
		RECT window_rect;

		if (!GetWindowRect(hwnd, &window_rect))
			error(L"GetWindowRect failed (0x%X)", GetLastError());

		const int32_t window_width = window_rect.right - window_rect.left;
		const int32_t window_height = window_rect.bottom - window_rect.top;

		InvalidateRect(hwnd, nullptr, false);

		PAINTSTRUCT ps;

		HDC hdc = BeginPaint(hwnd, &ps);

		RECT fill_rect{ 0, 0, window_width, window_height };

		FillRect(hdc, &fill_rect, attach->background_colour);

		if (hdc == nullptr)
			error(L"BeginPaint failed (0x%X)", GetLastError());

		Gdiplus::Graphics graphics{ hdc };
		
		const Gdiplus::Status graphics_status = graphics.GetLastStatus();
		if (graphics_status != Gdiplus::Status::Ok)
			error(L"Failed to create GDI+ graphics object (0x%X)", graphics_status);

		const int32_t image_width = attach->active_image->GetWidth();
		const int32_t image_height = attach->active_image->GetHeight();

		const float used_width = static_cast<float>(image_width) / static_cast<float>(window_width);
		const float used_height = static_cast<float>(image_height) / static_cast<float>(window_height);

		const float scaling = used_width > used_height
			? 1.0F / used_width
			: 1.0F / used_height;

		const int32_t dst_width = static_cast<int32_t>(image_width * scaling);
		const int32_t dst_height = static_cast<int32_t>(image_height * scaling);

		const int32_t leftover_width = window_width - dst_width;
		const int32_t leftover_height = window_height - dst_height;

		Gdiplus::Rect dst_rect{ leftover_width / 2, leftover_height / 2, dst_width, dst_height };

		graphics.DrawImage(attach->active_image, dst_rect, 0, 0, image_width, image_height, Gdiplus::Unit::UnitPixel, nullptr, nullptr, nullptr);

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
	
	if (startup_status != Gdiplus::Status::Ok)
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

	MainWindowAttach attach{ nullptr, CreateSolidBrush(RGB(0, 0, 0)), false, WINDOWPLACEMENT{}, DirectoryInfo{} };

	init_directory_info(argv[1], &attach.directory_info);

	const HWND hwnd = CreateWindowExW(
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

	if (hwnd == nullptr)
		error(L"CreateWindowExW failed (0x%X)", GetLastError());

	if (attach.directory_info.filename_count != 0)
	{
		attach.active_image = open_image_at_current_index(&attach.directory_info);

		set_window_title_to_current_index(hwnd, &attach.directory_info);
	}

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
}
