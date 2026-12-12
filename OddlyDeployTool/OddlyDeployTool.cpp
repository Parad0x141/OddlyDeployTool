// OddlyDeployTool.cpp : the entry point of the tool.
//
// The window is a plain Win32 window rather than a dialog template,
// because ImGui draws into its client area: the layout lives in
// DrawInterface below instead of in an .rc file. The message loop
// is the standard one, and a frame is three calls into the
// renderer.

#include <windows.h>

#include "Renderer.hpp"

// ImGui keeps this one out of its header on purpose, so that the
// header does not drag <windows.h> into every file that includes
// it, and asks each application to copy the line instead. The
// return value is a claim, the same one the window procedure
// makes: non zero means the message was consumed
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
	HWND window, UINT message, WPARAM wParam, LPARAM lParam);

namespace
{
	// The window procedure needs the renderer when the size changes
	// and has no other way to reach it. It is set once the renderer
	// is up, which also keeps ImGui out of the messages the window
	// receives while it is being created
	Renderer* g_renderer = nullptr;

	LRESULT CALLBACK WindowProcedure(HWND window, UINT message,
		WPARAM wParam, LPARAM lParam)
	{
		if (g_renderer != nullptr &&
			ImGui_ImplWin32_WndProcHandler(window, message, wParam, lParam))
			return TRUE;

		switch (message)
		{
		case WM_SIZE:
			if (g_renderer != nullptr && wParam != SIZE_MINIMIZED)
				g_renderer->Resize(LOWORD(lParam), HIWORD(lParam));
			return 0;

		case WM_DESTROY:
			PostQuitMessage(0);
			return 0;
		}

		return DefWindowProcW(window, message, wParam, lParam);
	}

	// The five zones of the tool, added one at a time. For now only
	// the frame they will live in
	void DrawInterface()
	{
		ImGui::Begin("Oddly Deploy Tool");
		ImGui::TextUnformatted(
			"The release folder, the two games, the destination and "
			"the deploy button come next.");
		ImGui::End();
	}
}


// Returns only once the window is gone, because the loop below runs
// until WM_DESTROY posts WM_QUIT. The subsystem of this project has
// to be Windows for it to link: a console entry point would never
// be called
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
	WNDCLASSEXW windowClass = { sizeof(windowClass) };
	windowClass.style = CS_CLASSDC;
	windowClass.lpfnWndProc = WindowProcedure;
	windowClass.hInstance = instance;
	windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	windowClass.lpszClassName = L"OddlyDeployToolWindow";
	RegisterClassExW(&windowClass);

	HWND window = CreateWindowW(windowClass.lpszClassName,
		L"Oddly Deploy Tool", WS_OVERLAPPEDWINDOW, 100, 100, 900, 620,
		nullptr, nullptr, instance, nullptr);

	Renderer renderer;

	if (window == nullptr || !renderer.Init(window))
	{
		MessageBoxW(nullptr,
			L"The window or the graphics device could not be created.",
			L"Oddly Deploy Tool", MB_OK | MB_ICONERROR);

		if (window != nullptr)
			DestroyWindow(window);

		UnregisterClassW(windowClass.lpszClassName, instance);
		return 1;
	}

	g_renderer = &renderer;
	ShowWindow(window, SW_SHOWDEFAULT);
	UpdateWindow(window);

	bool running = true;

	while (running)
	{
		MSG message;

		while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
		{
			TranslateMessage(&message);
			DispatchMessageW(&message);
			running = message.message != WM_QUIT;
		}

		if (!running)
			break;

		renderer.BeginFrame();
		DrawInterface();
		renderer.Present();
	}

	// The window is already destroyed by now, WM_DESTROY is what
	// ended the loop. Only the class and the renderer are left
	g_renderer = nullptr;
	renderer.Shutdown();
	UnregisterClassW(windowClass.lpszClassName, instance);

	return 0;
}
