#include <utility>

#include <cstdarg>

#include <windows.h>
#include <strsafe.h>

#include <wincodec.h>
#include <Shlwapi.h>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "Shlwapi.lib")

using wchar = wchar_t;

struct Bitmap
{
	HBITMAP handle;

	int32_t width;

	int32_t height;
};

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
	Bitmap active_bitmap;

	IWICImagingFactory* wic_factory;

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
		const size_t name_length = wcslen(curr.cFileName);

		if ((curr.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE)) != 0)
			goto NEXT;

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

Bitmap bitmap_from_image_path(IWICImagingFactory* wic_factory, const wchar* path) noexcept
{
	IWICBitmapDecoder* decoder;
	const HRESULT decoder_result = wic_factory->CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder);

	if (decoder_result != S_OK)
		error(L"IWICImagingFactory->CreateDecoderFromFilename failed (0x%X)", decoder_result);


	IWICBitmapFrameDecode* frame = nullptr;
	const HRESULT frame_result = decoder->GetFrame(0, &frame);

	if (frame_result != S_OK)
		error(L"IWICBitmapDecoder->GetFrame failed (0x%X)", frame_result);


	decoder->Release();


	IWICMetadataQueryReader* metadata = nullptr;
	const HRESULT metadata_result = frame->GetMetadataQueryReader(&metadata);

	if (metadata_result != S_OK)
		error(L"IWICBitmapFrameDecode->GetMetadataQueryReader failed (0x%X)", metadata_result);


	PROPVARIANT orientation_var;
	PropVariantInit(&orientation_var);

	const HRESULT orientation_result = metadata->GetMetadataByName(L"System.Photo.Orientation", &orientation_var);

	if (orientation_result != S_OK)
		error(L"IWICMetadataQueryReader->GetMetadataByName(\"System.Photo.Orientation\") failed (0x%X)", orientation_result);

	if (orientation_var.vt != VT_UI2)
		error(L"Expected type of \"System.Photo.Orientation\" metadata to be VT_UI2");


	const uint32_t orientation = orientation_var.uiVal;


	const HRESULT clear_result = PropVariantClear(&orientation_var);

	if (clear_result != S_OK)
		error(L"PropVariantClear failed (0x%X)", clear_result);


	IWICBitmapSource* converted = nullptr;
	const HRESULT convert_result = WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA, frame, &converted);

	if (convert_result != S_OK)
		error(L"WICConvertBitmapSource failed (0x%X)", convert_result);

	frame->Release();


	WICBitmapTransformOptions transform;

	switch (orientation)
	{
	case 1:
		transform = WICBitmapTransformFlipVertical;
		break;

	case 2:
		transform = WICBitmapTransformRotate180;
		break;

	case 3:
		transform = WICBitmapTransformFlipHorizontal;
		break;

	case 4:
		transform = WICBitmapTransformRotate0;
		break;

	case 5:
		transform = WICBitmapTransformRotate270;
		break;

	case 6:
		transform = static_cast<WICBitmapTransformOptions>(WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal);
		break;

	case 7:
		transform = WICBitmapTransformRotate90;
		break;

	case 8:
		transform = static_cast<WICBitmapTransformOptions>(WICBitmapTransformRotate90 | WICBitmapTransformFlipVertical);
		break;

	default:
		error(L"Unexpected image orientation value %u (Expected 1 to 8)", orientation);
	}

	IWICBitmapFlipRotator* transformed = nullptr;
	const HRESULT transform_create_result = wic_factory->CreateBitmapFlipRotator(&transformed);


	if (transform_create_result != S_OK)
		error(L"IWICImagingFactory->CreateBitmapFlipRotator failed (0x%X)", transform_create_result);


	const HRESULT transform_result = transformed->Initialize(converted, transform);

	if (transform_result != S_OK)
		error(L"IWICBitmapFlipRotator->Initialize failed (0x%X)", transform_result);




	converted->Release();


	UINT width;
	UINT height;
	const HRESULT size_result = transformed->GetSize(&width, &height);

	if (size_result != S_OK)
		error(L"IWICBitmapSource->GetSize failed (0x%X)", size_result);


	BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

	const HDC hdc = GetDC(nullptr);

	void* pixels = nullptr;

	const HBITMAP bitmap = CreateDIBSection(hdc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);

	ReleaseDC(nullptr, hdc);

	if (bitmap == nullptr)
		error(L"CreateDIBSection failed (0x%X)", GetLastError());

	const UINT stride = width * 4;
	const UINT pixels_size = width * height * 4;

	const HRESULT copy_result = transformed->CopyPixels(nullptr, stride, pixels_size, static_cast<BYTE*>(pixels));

	if (copy_result != S_OK)
		error(L"IWICBitmapSource->CopyPixels failed (0x%X)", copy_result);


	transformed->Release();


	return Bitmap{ bitmap, static_cast<int32_t>(width), static_cast<int32_t>(height) };
}

Bitmap bitmap_from_current_index(IWICImagingFactory* wic_factory, DirectoryInfo* info) noexcept
{
	wchar full_path[8192];

	full_path_at_current_index(info, full_path, sizeof(full_path) / sizeof(full_path[0]));

	return bitmap_from_image_path(wic_factory, full_path);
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

			if (attach->active_bitmap.handle != nullptr)
			{
				if (!DeleteObject(attach->active_bitmap.handle))
					error(L"DeleteObject(HBITMAP) failed (0x%X)", GetLastError());

				attach->active_bitmap.handle = nullptr;
				attach->active_bitmap.width = 0;
				attach->active_bitmap.height = 0;
			}

			attach->active_bitmap = bitmap_from_current_index(attach->wic_factory, &attach->directory_info);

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

		if (!GetClientRect(hwnd, &window_rect))
			error(L"GetClientRect failed (0x%X)", GetLastError());

		const int32_t window_width = window_rect.right - window_rect.left;
		const int32_t window_height = window_rect.bottom - window_rect.top;

		const int32_t image_width = attach->active_bitmap.width;
		const int32_t image_height = attach->active_bitmap.height;

		int32_t dst_width;
		int32_t dst_height;

		if (window_width * image_height < window_height * image_width)
		{
			dst_width = window_width;
			dst_height = (image_height * window_width) / image_width;
		}
		else
		{
			dst_width = (image_width * window_height) / image_height;
			dst_height = window_height;
		}

		const int32_t dst_x = (window_width - dst_width) / 2;
		const int32_t dst_y = (window_height - dst_height) / 2;


		InvalidateRect(hwnd, nullptr, false);


		PAINTSTRUCT ps;

		const HDC hdc = BeginPaint(hwnd, &ps);

		if (hdc == nullptr)
			error(L"BeginPaint failed (0x%X)", GetLastError());

		RECT fill_rect{ 0, 0, window_width, window_height };

		if (!FillRect(hdc, &fill_rect, attach->background_colour))
			error(L"FillRect failed");

		POINT brush_origin;

		if (!GetBrushOrgEx(hdc, &brush_origin))
			error(L"GetBrushOrgEx failed");

		const HDC screen_hdc = GetDC(nullptr);
		const HDC memory_hdc = CreateCompatibleDC(screen_hdc);
		const HBITMAP prev_bitmap = static_cast<HBITMAP>(SelectObject(memory_hdc, attach->active_bitmap.handle));

		const int prev_stretch_mode = SetStretchBltMode(hdc, STRETCH_HALFTONE);

		if (!SetBrushOrgEx(hdc, brush_origin.x, brush_origin.y, nullptr))
			error(L"SetBrushOrgEx failed");

		StretchBlt(hdc, dst_x, dst_y, dst_width, dst_height, memory_hdc, 0, 0, image_width, image_height, SRCCOPY);

		SetStretchBltMode(hdc, prev_stretch_mode);

		SelectObject(memory_hdc, prev_bitmap);
		DeleteDC(memory_hdc);
		ReleaseDC(nullptr, screen_hdc);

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


	const HRESULT com_init_result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

	if (com_init_result != S_OK)
		error(L"CoInitializeEx failed (0x%X)", com_init_result);


	IWICImagingFactory* wic_factory = nullptr;
	const HRESULT wic_factory_result = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic_factory));

	if (wic_factory_result != S_OK)
		error(L"CoCreateInstance(CLSID_WICImagingFactory) failed (0x%X)", wic_factory);


	const HBRUSH background_brush = CreateSolidBrush(RGB(0, 0, 0));

	if (background_brush == nullptr)
		error(L"CreateSolidBrush failed");

	MainWindowAttach attach{ Bitmap{}, wic_factory, background_brush, false, WINDOWPLACEMENT{}, DirectoryInfo{} };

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
		attach.active_bitmap = bitmap_from_current_index(attach.wic_factory, &attach.directory_info);

		set_window_title_to_current_index(hwnd, &attach.directory_info);
	}


	MSG msg;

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
