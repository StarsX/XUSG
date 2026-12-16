//--------------------------------------------------------------------------------------
// Copyright (c) XU, Tianchen. All rights reserved.
//--------------------------------------------------------------------------------------

#ifdef _WIN32
#include "XUSG_DX12.h"
#include "XUSGCommand_DX12.h"
#include "XUSGResource_DX12.h"
#include "XUSGEnum_DX12.h"

using namespace std;
using namespace XUSG;

string XUSG::HrToString(uint32_t hr)
{
	char s_str[64] = {};
	sprintf_s(s_str, "HRESULT of 0x%08X", hr);

	return string(s_str);
}

wstring XUSG::GetDebugObjectName(ID3D12Object* pObject)
{
	if (!pObject) return {};

	UINT size = 0;
	const auto hr = pObject->GetPrivateData(WKPDID_D3DDebugObjectNameW, &size, nullptr);
	if ((FAILED(hr) && hr != DXGI_ERROR_MORE_DATA) || !size) return {};

	wstring name((size + sizeof(wchar_t) - 1) / sizeof(wchar_t), L'\0');
	if (FAILED(pObject->GetPrivateData(WKPDID_D3DDebugObjectNameW, &size, name.data()))) return {};

	name.resize(size / sizeof(wchar_t));
	while (!name.empty() && name.back() == L'\0') name.pop_back();

	return name;
}

Device_DX12::Device_DX12()
{
}

Device_DX12::~Device_DX12()
{
}

bool Device_DX12::GetCommandQueue(CommandQueue* pCommandQueue, CommandListType type,
	CommandQueueFlag flags, int32_t priority, uint32_t nodeMask, const wchar_t* name)
{
	return pCommandQueue->Create(this, type, flags, priority, nodeMask, name);
}

bool Device_DX12::GetCommandAllocator(CommandAllocator* pCommandAllocator,
	CommandListType type, const wchar_t* name)
{
	return pCommandAllocator->Create(this, type, name);
}

bool Device_DX12::GetCommandList(CommandList* pCommandList, uint32_t nodeMask, CommandListType type,
	uint8_t numAllocators, CommandAllocator* const* ppAllocators, const Pipeline& pipeline, const wchar_t* name)
{
	return pCommandList->Create(this, nodeMask, type, numAllocators, ppAllocators, pipeline, name);
}

bool Device_DX12::GetFence(Fence* pFence, uint64_t initialValue, FenceFlag flags, const wchar_t* name)
{
	return pFence->Create(this, initialValue, flags, name);
}

bool Device_DX12::MakeResident(uint32_t numObjects, void* const* ppObjects)
{
	vector<ID3D12Pageable*> objects(numObjects);
	for (auto i = 0u; i < numObjects; ++i) objects[i] = static_cast<ID3D12Pageable*>(ppObjects[i]);
	V_RETURN(m_device->MakeResident(numObjects, objects.data()), cerr, false);

	return true;
}

bool Device_DX12::Evict(uint32_t numObjects, void* const* ppObjects)
{
	vector<ID3D12Pageable*> objects(numObjects);
	for (auto i = 0u; i < numObjects; ++i) objects[i] = static_cast<ID3D12Pageable*>(ppObjects[i]);
	V_RETURN(m_device->Evict(numObjects, objects.data()), cerr, false);

	return true;
}

namespace
{
	DX12DeviceCreateHook g_dx12DeviceCreateHook = nullptr;
}

void XUSG::SetDX12DeviceCreateHook(DX12DeviceCreateHook hook)
{
	g_dx12DeviceCreateHook = hook;
}

uint32_t Device_DX12::Create(void* pAdapter, uint32_t minFeatureLevel, const wchar_t* name)
{
	m_adapter = static_cast<IDXGIAdapter*>(pAdapter);
	const auto featureLevel = static_cast<D3D_FEATURE_LEVEL>(minFeatureLevel);

	uint32_t hr;
	if (g_dx12DeviceCreateHook)
		hr = g_dx12DeviceCreateHook(m_adapter.get(), featureLevel, m_device.put(), name);
	else
	{
		hr = D3D12CreateDevice(m_adapter.get(), featureLevel, IID_PPV_ARGS(&m_device));
		if (SUCCEEDED(hr) && name) m_device->SetName(name);
	}

	if (!m_adapter) queryAdapter();

	return hr;
}

uint32_t Device_DX12::GetDeviceRemovedReason() const
{
	return m_device->GetDeviceRemovedReason();
}

void Device_DX12::Create(void* pNativeHandle)
{
	m_device = pNativeHandle;
	m_adapter = nullptr;
	queryAdapter();
}

void* Device_DX12::GetNativeHandle() const
{
	return m_device.get();
}

void* Device_DX12::GetAdapterNativeHandle() const
{
	return m_adapter.get();
}

void Device_DX12::queryAdapter()
{
	m_adapter = nullptr;
	if (!m_device) return;

	com_ptr<IDXGIDevice> dxgiDevice;
	if (FAILED(m_device->QueryInterface(IID_PPV_ARGS(&dxgiDevice)))) return;

	dxgiDevice->GetAdapter(m_adapter.put());
}

void* Device_DX12::GetBackend()
{
	return this;
}

//--------------------------------------------------------------------------------------

Fence_DX12::Fence_DX12()
{
}

Fence_DX12::~Fence_DX12()
{
}

bool Fence_DX12::Create(Device* pDevice, uint64_t initialValue, FenceFlag flags, const wchar_t* name)
{
	const auto pDxDevice = static_cast<ID3D12Device*>(pDevice->GetNativeHandle());

	assert(pDxDevice);
	V_RETURN(pDxDevice->CreateFence(initialValue, GetDX12FenceFlags(flags), IID_PPV_ARGS(&m_fence)), cerr, false);
	if (name) m_fence->SetName(name);

	return true;
}

bool Fence_DX12::SetEventOnCompletion(uint64_t value, void* hEvent)
{
	V_RETURN(m_fence->SetEventOnCompletion(value, hEvent), cerr, false);

	return true;
}

bool Fence_DX12::Signal(uint64_t value)
{
	V_RETURN(m_fence->Signal(value), cerr, false);

	return true;
}

uint64_t Fence_DX12::GetCompletedValue() const
{
	return m_fence->GetCompletedValue();
}

void Fence_DX12::Create(uint64_t nativeHandle, Device* pDevice)
{
	(void)pDevice;
	m_fence = reinterpret_cast<ID3D12Fence*>(nativeHandle);
}

uint64_t Fence_DX12::GetNativeHandle() const
{
	return reinterpret_cast<uintptr_t>(m_fence.get());
}

void* Fence_DX12::GetBackend()
{
	return this;
}

//--------------------------------------------------------------------------------------

CommandLayout_DX12::CommandLayout_DX12()
{
}

CommandLayout_DX12::~CommandLayout_DX12()
{
}

bool CommandLayout_DX12::Create(Device* pDevice, uint32_t byteStride, uint32_t numArguments,
	const IndirectArgument* pArguments, const PipelineLayout& pipelineLayout, uint32_t nodeMask,
	const wchar_t* name)
{
	vector<D3D12_INDIRECT_ARGUMENT_DESC> argDescs(numArguments);
	for (auto i = 0u; i < numArguments; ++i)
	{
		const auto& argument = pArguments[i];
		auto& argDesc = argDescs[i];
		argDesc.Type = GetDX12IndirectArgumentType(argument.Type);

		switch (argument.Type)
		{
		case IndirectArgumentType::VERTEX_BUFFER_VIEW:
			argDesc.VertexBuffer.Slot = argument.VertexBuffer.Slot;
			break;
		case IndirectArgumentType::CONSTANT:
			argDesc.Constant.RootParameterIndex = argument.Constant.Index;
			argDesc.Constant.DestOffsetIn32BitValues = argument.Constant.DestOffsetIn32BitValues;
			argDesc.Constant.Num32BitValuesToSet = argument.Constant.Num32BitValuesToSet;
			break;
		case IndirectArgumentType::CONSTANT_BUFFER_VIEW:
			argDesc.ConstantBufferView.RootParameterIndex = argument.CbvSrvUav.Index;
			break;
		case IndirectArgumentType::SHADER_RESOURCE_VIEW:
			argDesc.ShaderResourceView.RootParameterIndex = argument.CbvSrvUav.Index;
			break;
		case IndirectArgumentType::UNORDERED_ACCESS_VIEW:
			argDesc.UnorderedAccessView.RootParameterIndex = argument.CbvSrvUav.Index;
			break;
		case IndirectArgumentType::INCREMENTING_CONSTANT:
			argDesc.IncrementingConstant.RootParameterIndex = argument.Constant.Index;
			argDesc.IncrementingConstant.DestOffsetIn32BitValues = argument.Constant.DestOffsetIn32BitValues;
			break;
		}
	}

	D3D12_COMMAND_SIGNATURE_DESC desc;
	desc.ByteStride = byteStride;
	desc.NumArgumentDescs = numArguments;
	desc.pArgumentDescs = argDescs.data();
	desc.NodeMask = nodeMask;

	const auto pDxDevice = static_cast<ID3D12Device*>(pDevice->GetNativeHandle());

	assert(pDxDevice);
	V_RETURN(pDxDevice->CreateCommandSignature(&desc, static_cast<ID3D12RootSignature*>(pipelineLayout),
		IID_PPV_ARGS(&m_commandSignature)), cerr, false);
	if (name) m_commandSignature->SetName(name);

	return true;
}

void CommandLayout_DX12::Create(uint64_t nativeHandle, Device* pDevice)
{
	(void)pDevice;
	m_commandSignature = reinterpret_cast<ID3D12CommandSignature*>(nativeHandle);
}

uint64_t CommandLayout_DX12::GetNativeHandle() const
{
	return reinterpret_cast<uintptr_t>(m_commandSignature.get());
}

void* CommandLayout_DX12::GetBackend()
{
	return this;
}

//--------------------------------------------------------------------------------------

SwapChain_DX12::SwapChain_DX12() :
	m_allowTearing(false)
{
}

SwapChain_DX12::~SwapChain_DX12()
{
}

bool SwapChain_DX12::Create(void* pFactory, void* hWnd, void* pDevice, uint8_t bufferCount,
	uint32_t width, uint32_t height, Format format, SwapChainFlag flags, bool windowed)
{
	const auto pDXGIFactory = static_cast<IDXGIFactory5*>(pFactory);

	BOOL allowTearing = FALSE;
	const auto hr = pDXGIFactory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,
		&allowTearing, sizeof(allowTearing));
	m_allowTearing = SUCCEEDED(hr) && allowTearing;
	if (!m_allowTearing) flags &= ~SwapChainFlag::ALLOW_TEARING;

	// Describe and create the swap chain.
	DXGI_SWAP_CHAIN_DESC1 swapChainDesc = {};
	swapChainDesc.BufferCount = bufferCount;
	swapChainDesc.Width = width;
	swapChainDesc.Height = height;
	swapChainDesc.Format = GetDXGIFormat(format);
	swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
	swapChainDesc.SampleDesc.Count = 1;
	swapChainDesc.Flags = GetDXGISwapChainFlags(flags);

	DXGI_SWAP_CHAIN_FULLSCREEN_DESC fullscreenDesc = {};
	fullscreenDesc.Windowed = windowed;

	com_ptr<IDXGISwapChain1> swapChain = nullptr;
	V_RETURN(pDXGIFactory->CreateSwapChainForHwnd(
		static_cast<IUnknown*>(pDevice),	// Swap chain needs the queue so that it can force a flush on it.
		static_cast<HWND>(hWnd),
		&swapChainDesc,
		windowed ? nullptr : &fullscreenDesc,
		nullptr,
		swapChain.put()),
		cerr, false);

	// Store the swap chain.
	V_RETURN(swapChain->QueryInterface(IID_PPV_ARGS(&m_swapChain)), cerr, false);

	return true;
}

bool SwapChain_DX12::Present(uint8_t syncInterval, PresentFlag flags)
{
	if (!m_allowTearing) flags &= ~PresentFlag::ALLOW_TEARING;
	V_RETURN(m_swapChain->Present(syncInterval, GetDXGIPresentFlags(flags)), cerr, false);

	return true;
}

bool SwapChain_DX12::PresentEx(uint8_t syncInterval, PresentFlag flags, uint32_t dirtyRectsCount,
	const RectRange* pDirtyRects, const RectRange* pScrollRect, const Point* pScrollOffset)
{
	m_dirtyRects.resize(dirtyRectsCount);
	for (auto i = 0u; i < dirtyRectsCount; ++i)
	{
		m_dirtyRects[i].left = pDirtyRects[i].Left;
		m_dirtyRects[i].top = pDirtyRects[i].Top;
		m_dirtyRects[i].right = pDirtyRects[i].Right;
		m_dirtyRects[i].bottom = pDirtyRects[i].Bottom;
	}

	RECT scrollRect = {};
	if (pScrollRect)
	{
		scrollRect.left = pScrollRect->Left;
		scrollRect.top = pScrollRect->Top;
		scrollRect.right = pScrollRect->Right;
		scrollRect.bottom = pScrollRect->Bottom;
	}

	POINT scrollOffset = {};
	if (pScrollOffset)
	{
		scrollOffset.x = pScrollOffset->X;
		scrollOffset.y = pScrollOffset->Y;
	}

	DXGI_PRESENT_PARAMETERS params = {};
	params.DirtyRectsCount = dirtyRectsCount;
	params.pDirtyRects = pDirtyRects ? m_dirtyRects.data() : nullptr;
	params.pScrollRect = pScrollRect ? &scrollRect : nullptr;
	params.pScrollOffset = pScrollOffset ? &scrollOffset : nullptr;

	if (!m_allowTearing) flags &= ~PresentFlag::ALLOW_TEARING;
	V_RETURN(m_swapChain->Present1(syncInterval, GetDXGIPresentFlags(flags), &params), cerr, false);

	return true;
}

bool SwapChain_DX12::GetBuffer(uint8_t buffer, Resource* pResource) const
{
	const auto p = AsDX12(pResource);
	assert(p);

	V_RETURN(m_swapChain->GetBuffer(buffer, IID_PPV_ARGS(&p->GetResource())), cerr, false);

	return true;
}

uint32_t SwapChain_DX12::ResizeBuffers(uint8_t bufferCount, uint32_t width,
	uint32_t height, Format format, SwapChainFlag flags)
{
	if (!m_allowTearing) flags &= ~SwapChainFlag::ALLOW_TEARING;
	return m_swapChain->ResizeBuffers(bufferCount, width, height,
		GetDXGIFormat(format), GetDXGISwapChainFlags(flags));
}

uint8_t SwapChain_DX12::GetCurrentBackBufferIndex()
{
	return m_swapChain->GetCurrentBackBufferIndex();
}

void SwapChain_DX12::Create(uint64_t nativeHandle)
{
	m_swapChain = reinterpret_cast<IDXGISwapChain3*>(nativeHandle);
}

uint64_t SwapChain_DX12::GetNativeHandle() const
{
	return reinterpret_cast<uintptr_t>(m_swapChain.get());
}

void* SwapChain_DX12::GetBackend()
{
	return this;
}

void XUSG::GetDX12BlobData(const Blob& blob, const void** ppData, size_t* pSize)
{
	const auto pBlob = static_cast<ID3DBlob*>(blob);
	if (ppData) *ppData = pBlob->GetBufferPointer();
	if (pSize) *pSize = pBlob->GetBufferSize();
}

Blob XUSG::GetDX12PipelineCache(Pipeline pipeline)
{
	com_ptr<ID3DBlob> blob;
	V_RETURN(static_cast<ID3D12PipelineState*>(pipeline)->GetCachedBlob(blob.put()), cerr, nullptr);

	return blob.get();
}

Device_DX12* XUSG::AsDX12(Device* p)
{
	assert(!p || p->GetBackend());
	return static_cast<Device_DX12*>(p ? p->GetBackend() : nullptr);
}

CommandLayout_DX12* XUSG::AsDX12(CommandLayout* p)
{
	assert(!p || p->GetBackend());
	return static_cast<CommandLayout_DX12*>(p ? p->GetBackend() : nullptr);
}

SwapChain_DX12* XUSG::AsDX12(SwapChain* p)
{
	assert(!p || p->GetBackend());
	return static_cast<SwapChain_DX12*>(p ? p->GetBackend() : nullptr);
}
#endif
