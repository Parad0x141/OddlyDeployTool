// Renderer.hpp : the device, the swap chain and the ImGui context
// of the tool.
//
// This is plumbing: once it works it never changes again, so it
// sits apart from the interface it draws. The window owns none of
// it, it only asks for a frame and reports when its size changes.

#pragma once

#include <windows.h>
#include <d3d11.h>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#include "Style.hpp" // ApplyOddlyStyle, the one call that dresses ImGui

// The one library this file needs, declared here rather than in the
// project settings so it travels with the code that uses it
#pragma comment(lib, "d3d11.lib")

struct Renderer
{
	// Brings the context up first, then the device: Shutdown below
	// calls into ImGui, so the context has to exist on every path
	// that reaches it, including the ones that fail halfway
	bool Init(HWND window)
	{
		IMGUI_CHECKVERSION();
		ImGui::CreateContext();

		// No ini file. ImGui would drop one next to the executable,
		// and the folder this tool writes into is meant to hold the
		// release and nothing else
		ImGui::GetIO().IniFilename = nullptr;

		// The look, and the one number everything in it is scaled
		// by: the DPI of the monitor the window is on, read here
		// because this is the first place the window and the
		// context both exist. It has to happen before the first
		// frame, since that is when the font is rasterised. The
		// call is qualified because the renderer lives outside the
		// namespace of the tool and the style does not
		OddlyDeployTool::ApplyOddlyStyle(DpiScale(window));

		if (!CreateDevice(window) || !ImGui_ImplWin32_Init(window) ||
			!ImGui_ImplDX11_Init(device, context))
		{
			Shutdown();
			return false;
		}

		return true;
	}

	// One frame, in the only order that works: the backends fill
	// the IO, then ImGui opens the frame. The interface adds its
	// widgets after this, and Present closes it
	void BeginFrame()
	{
		ImGui_ImplDX11_NewFrame();
		ImGui_ImplWin32_NewFrame();
		ImGui::NewFrame();
	}

	void Present()
	{
		// Freezes this frame's widgets into draw data. GetDrawData
		// returns null until this runs, and the backend below reads
		// it without asking, so this comes before the target check
		// and not after it
		ImGui::Render();

		// A null target means the last resize could not rebuild it.
		// The GPU work is skipped, the next resize brings it back
		if (target == nullptr)
			return;

		const float background[4] = { 0.13f, 0.14f, 0.16f, 1.00f };
		context->OMSetRenderTargets(1, &target, nullptr);
		context->ClearRenderTargetView(target, background);

		ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
		swapChain->Present(1, 0);
	}

	// Called from the window procedure on every size change. The
	// minimized size is excluded, zero would make the swap chain
	// refuse the call
	void Resize(UINT width, UINT height)
	{
		if (swapChain == nullptr || width == 0 || height == 0)
			return;

		ReleaseTarget();

		if (FAILED(swapChain->ResizeBuffers(
			0, width, height, DXGI_FORMAT_UNKNOWN, 0)))
			return;

		CreateTarget();
	}

	void Shutdown()
	{
		ImGui_ImplDX11_Shutdown();
		ImGui_ImplWin32_Shutdown();
		ImGui::DestroyContext();

		ReleaseTarget();

		if (context != nullptr) { context->Release(); context = nullptr; }
		if (swapChain != nullptr) { swapChain->Release(); swapChain = nullptr; }
		if (device != nullptr) { device->Release(); device = nullptr; }
	}

private:
	// The monitor's DPI as a scale: 1.0 at 96 dots per inch, 1.25
	// on the 125 percent screen this tool was built on. Zero comes
	// back from a window that is already gone, and 96 is the only
	// honest answer for one that cannot say
	static float DpiScale(HWND window)
	{
		const UINT dpi = GetDpiForWindow(window);
		return static_cast<float>(dpi == 0 ? 96u : dpi) / 96.0f;
	}

	// The whole output in one call: the device and its immediate
	// context, the swap chain bound to the window, and the view the
	// frame is drawn into
	bool CreateDevice(HWND window)
	{
		DXGI_SWAP_CHAIN_DESC description = {};
		description.BufferCount = 2;
		description.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		description.OutputWindow = window;
		description.SampleDesc.Count = 1;
		description.Windowed = TRUE;
		description.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

		IDXGISwapChain* newChain = nullptr;
		ID3D11Device* newDevice = nullptr;
		ID3D11DeviceContext* newContext = nullptr;

		const HRESULT created = D3D11CreateDeviceAndSwapChain(
			nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
			D3D11_SDK_VERSION, &description, &newChain, &newDevice,
			nullptr, &newContext);

		if (FAILED(created))
			return false;

		swapChain = newChain;
		device = newDevice;
		context = newContext;

		return CreateTarget();
	}

	// The back buffer of the swap chain, seen as something that can
	// be drawn into. Every resize goes through here, which is why
	// it is separate from CreateDevice
	bool CreateTarget()
	{
		ID3D11Texture2D* backBuffer = nullptr;

		if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer))))
			return false;

		const HRESULT viewed = device->CreateRenderTargetView(
			backBuffer, nullptr, &target);
		backBuffer->Release();

		return SUCCEEDED(viewed);
	}

	// The swap chain cannot be resized while a view still holds a
	// reference to its buffer, so this runs first, every time
	void ReleaseTarget()
	{
		if (target != nullptr)
		{
			target->Release();
			target = nullptr;
		}
	}

	ID3D11Device* device = nullptr;
	ID3D11DeviceContext* context = nullptr;
	IDXGISwapChain* swapChain = nullptr;
	ID3D11RenderTargetView* target = nullptr;
};
