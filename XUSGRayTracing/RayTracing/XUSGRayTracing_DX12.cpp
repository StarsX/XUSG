//--------------------------------------------------------------------------------------
// Copyright (c) XU, Tianchen. All rights reserved.
//--------------------------------------------------------------------------------------

#ifdef _WIN32
#include "Core/XUSG_DX12.h"
#include "XUSGRayTracing_DX12.h"

using namespace std;
using namespace XUSG::RayTracing;

#define APPEND_FLAG(type, dx12Type, flags, flag, none) (static_cast<bool>(flags & type::flag) ? dx12Type##_##flag : dx12Type##_##none)
#define APPEND_BUILD_FLAG(flags, flag) APPEND_FLAG(BuildFlag, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG, flags, flag, NONE)
#define APPEND_GEOMETRY_FLAG(flags, flag) APPEND_FLAG(GeometryFlag, D3D12_RAYTRACING_GEOMETRY_FLAG, flags, flag, NONE)
#define APPEND_INSTANCE_FLAG(flags, flag) APPEND_FLAG(InstanceFlag, D3D12_RAYTRACING_INSTANCE_FLAG, flags, flag, NONE)

Device_DX12::Device_DX12() :
	m_hasClustersAndPTLAS(false)
{
}

Device_DX12::~Device_DX12()
{
}

uint32_t Device_DX12::Create(void* pAdapter, uint32_t minFeatureLevel, const wchar_t* name)
{
	return Create(pAdapter, minFeatureLevel, 0, name);
}

uint32_t Device_DX12::Create(void* pAdapter, uint32_t minFeatureLevel, uint8_t flags, const wchar_t* name)
{
	const auto hr = XUSG::Device_DX12::Create(pAdapter, minFeatureLevel, name);
	if (FAILED(hr)) return hr;

	return createInterface(flags) ? hr : static_cast<uint32_t>(E_FAIL);
}

void Device_DX12::Create(void* pNativeHandle)
{
	XUSG::Device_DX12::Create(pNativeHandle);
	createInterface();
}

void* Device_DX12::GetRTHandle() const
{
	return m_deviceRT.get();
}

void* Device_DX12::GetRTBackend()
{
	return this;
}

bool Device_DX12::HasClustersAndPTLAS() const
{
	return m_hasClustersAndPTLAS;
}

void Device_DX12::GetRTASOperationPrebuildInfo(const RTASOperationInputs& desc, RTASPrebuildInfo& info) const
{
	assert(m_hasClustersAndPTLAS);
	assert(m_deviceRT2);

	m_deviceRT2->GetRTASOperationPrebuildInfo(reinterpret_cast<const D3D12_RTAS_OPERATION_INPUTS*>(&desc),
		reinterpret_cast<D3D12_RTAS_OPERATION_PREBUILD_INFO*>(&info));
}

bool Device_DX12::createInterface(uint8_t flags)
{
	const auto hr = D3D12CreateRaytracingFallbackDevice(m_device.get(), flags, 0, IID_PPV_ARGS(&m_deviceRT));
	if (FAILED(hr))
	{
		OutputDebugString(L"Couldn't get DirectX Raytracing Fallback interface for the device.\n");

		return false;
	}

	m_hasClustersAndPTLAS = false;
	m_deviceRT2 = nullptr;
	if (SUCCEEDED(m_device->QueryInterface(IID_PPV_ARGS(&m_deviceRT2))))
	{
		D3D12_FEATURE_DATA_D3D12_OPTIONS_RAYTRACING2 options = {};
		const auto hrFeature = m_device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS_RAYTRACING2, &options, sizeof(options));
		m_hasClustersAndPTLAS = SUCCEEDED(hrFeature) && options.ClustersAndPTLASSupported;
	}

	return true;
}

Device_DX12* XUSG::RayTracing::AsDX12(Device* p)
{
	assert(!p || p->GetRTBackend());
	return static_cast<Device_DX12*>(p ? p->GetRTBackend() : nullptr);
}

D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS XUSG::RayTracing::GetDXRBuildFlag(BuildFlag buildFlag)
{
	static const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS buildFlags[] =
	{
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE,
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_COMPACTION,
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE,
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD,
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_MINIMIZE_MEMORY,
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE,
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_OMM_UPDATE,
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_DISABLE_OMMS
	};

	if (buildFlag == BuildFlag::NONE) return D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;

	const auto index = XUSG::Log2(static_cast<uint32_t>(buildFlag));

	return buildFlags[index];
}

D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS XUSG::RayTracing::GetDXRBuildFlags(BuildFlag buildFlags)
{
	auto flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
	flags |= APPEND_BUILD_FLAG(buildFlags, ALLOW_UPDATE);
	flags |= APPEND_BUILD_FLAG(buildFlags, ALLOW_COMPACTION);
	flags |= APPEND_BUILD_FLAG(buildFlags, PREFER_FAST_TRACE);
	flags |= APPEND_BUILD_FLAG(buildFlags, PREFER_FAST_BUILD);
	flags |= APPEND_BUILD_FLAG(buildFlags, MINIMIZE_MEMORY);
	flags |= APPEND_BUILD_FLAG(buildFlags, PERFORM_UPDATE);
	flags |= APPEND_BUILD_FLAG(buildFlags, ALLOW_OMM_UPDATE);
	flags |= APPEND_BUILD_FLAG(buildFlags, ALLOW_DISABLE_OMMS);

	return flags;
}

D3D12_RAYTRACING_GEOMETRY_FLAGS XUSG::RayTracing::GetDXRGeometryFlag(GeometryFlag geometryFlag)
{
	static const D3D12_RAYTRACING_GEOMETRY_FLAGS geometryFlags[] =
	{
		D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE,
		D3D12_RAYTRACING_GEOMETRY_FLAG_NO_DUPLICATE_ANYHIT_INVOCATION
	};

	if (geometryFlag == GeometryFlag::NONE) return D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;

	const auto index = XUSG::Log2(static_cast<uint32_t>(geometryFlag));

	return geometryFlags[index];
}

D3D12_RAYTRACING_GEOMETRY_FLAGS XUSG::RayTracing::GetDXRGeometryFlags(GeometryFlag geometryFlags)
{
	auto flags = D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
	flags |= static_cast<bool>(geometryFlags & GeometryFlag::FULL_OPAQUE) ?
		D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE : D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
	flags |= APPEND_GEOMETRY_FLAG(geometryFlags, NO_DUPLICATE_ANYHIT_INVOCATION);

	return flags;
}

D3D12_RAYTRACING_INSTANCE_FLAGS XUSG::RayTracing::GetDXRInstanceFlag(InstanceFlag instanceFlag)
{
	static const D3D12_RAYTRACING_INSTANCE_FLAGS instanceFlags[] =
	{
		D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE,
		D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_FRONT_COUNTERCLOCKWISE,
		D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_OPAQUE,
		D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_NON_OPAQUE,
		D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_OMM_2_STATE,
		D3D12_RAYTRACING_INSTANCE_FLAG_DISABLE_OMMS
	};

	if (instanceFlag == InstanceFlag::NONE) return D3D12_RAYTRACING_INSTANCE_FLAG_NONE;

	const auto index = XUSG::Log2(static_cast<uint32_t>(instanceFlag));

	return instanceFlags[index];
}

D3D12_RAYTRACING_INSTANCE_FLAGS XUSG::RayTracing::GetDXRInstanceFlags(InstanceFlag instanceFlags)
{
	auto flags = D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
	flags |= static_cast<bool>(instanceFlags & InstanceFlag::TRIANGLE_CULL_DISABLE) ?
		D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE : D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
	flags |= APPEND_INSTANCE_FLAG(instanceFlags, TRIANGLE_FRONT_COUNTERCLOCKWISE);
	flags |= APPEND_INSTANCE_FLAG(instanceFlags, FORCE_OPAQUE);
	flags |= APPEND_INSTANCE_FLAG(instanceFlags, FORCE_NON_OPAQUE);
	flags |= APPEND_INSTANCE_FLAG(instanceFlags, FORCE_OMM_2_STATE);
	flags |= APPEND_INSTANCE_FLAG(instanceFlags, DISABLE_OMMS);

	return flags;
}
#endif
