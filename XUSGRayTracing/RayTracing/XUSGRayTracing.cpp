//--------------------------------------------------------------------------------------
// Copyright (c) XU, Tianchen. All rights reserved.
//--------------------------------------------------------------------------------------

#ifdef _WIN32
#include "Core/XUSG_DX12.h"
#include "Core/XUSGCommand_DX12.h"
#include "Core/XUSGResource_DX12.h"
#include "Core/XUSGPipelineLayout_DX12.h"
#include "Ultimate/XUSGUltimate_DX12.h"
#endif
#include "XUSGRayTracing.h"
#ifdef _WIN32
#include "XUSGRayTracing_DX12.h"
#include "XUSGAccelerationStructure_DX12.h"
#include "XUSGCluster_DX12.h"
#include "XUSGShaderTable_DX12.h"
#include "XUSGRayTracingCommand_DX12.h"
#include "XUSGRayTracingPipelineLayout_DX12.h"
#include "XUSGRayTracingState_DX12.h"
#endif
#ifndef XUSG_NO_VULKAN
#include "Core/XUSG_VK.h"
#include "XUSGRayTracing_VK.h"
#include "XUSGAccelerationStructure_VK.h"
#include "XUSGCluster_VK.h"
#include "XUSGShaderTable_VK.h"
#include "XUSGRayTracingCommand_VK.h"
#include "XUSGRayTracingPipelineLayout_VK.h"
#include "XUSGRayTracingState_VK.h"
#endif

using namespace std;
using namespace XUSG;
using namespace XUSG::RayTracing;

#ifdef XUSG_NO_VULKAN
#define XUSG_IF_VK(...)
#else
#define XUSG_IF_VK(...) if (XUSG::Device::GetApi() == API::VULKAN) { __VA_ARGS__ }
#endif

bool AccelerationStructure::AllocateDestBuffer(Device* pDevice, Buffer* pDestBuffer, size_t byteWidth,
	uint32_t numSRVs, const uintptr_t* firstSrvElements, uint32_t numUAVs, const uintptr_t* firstUavElements,
	MemoryFlag memoryFlags, const wchar_t* name, uint32_t maxThreads)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return AccelerationStructure_VK::AllocateDestBuffer(pDevice, pDestBuffer,
		byteWidth, numSRVs, firstSrvElements, numUAVs, firstUavElements,
		memoryFlags, name, maxThreads);)

#ifdef _WIN32
	return AccelerationStructure_DX12::AllocateDestBuffer(pDevice, pDestBuffer,
		byteWidth, numSRVs, firstSrvElements, numUAVs, firstUavElements,
		memoryFlags, name, maxThreads);
#else
	return false;
#endif
}

bool AccelerationStructure::AllocateUAVBuffer(Device* pDevice, Buffer* pBuffer, size_t byteWidth,
	ResourceState dstState, MemoryFlag memoryFlags, const wchar_t* name, uint32_t maxThreads)
{
	XUSG_N_RETURN(pBuffer->CreateResource(pDevice, byteWidth, ResourceFlag::ALLOW_UNORDERED_ACCESS,
		MemoryType::DEFAULT, memoryFlags, dstState, 0, nullptr, maxThreads), false);
	pBuffer->SetName(name);

	return true;
}

bool AccelerationStructure::AllocateUploadBuffer(Device* pDevice, Buffer* pBuffer,
	size_t byteWidth, void* pData, MemoryFlag memoryFlags, const wchar_t* name)
{
	XUSG_N_RETURN(pBuffer->CreateResource(pDevice, byteWidth,
		ResourceFlag::ACCELERATION_STRUCTURE_BUILD_INPUT,
		MemoryType::GPU_UPLOAD, memoryFlags), false);
	pBuffer->SetName(name);

	void* pMappedData = pBuffer->Map();
	memcpy(pMappedData, pData, byteWidth);
	pBuffer->Unmap();

	return true;
}

uint32_t AccelerationStructure::SetBarrier(ResourceBarrier* pBarriers, Resource* pResource, uint32_t numBarriers)
{
	pBarriers[numBarriers++] = { pResource, ResourceState::RAYTRACING_ACCELERATION_STRUCTURE,
		ResourceState::RAYTRACING_ACCELERATION_STRUCTURE };

	return numBarriers;
}

size_t AccelerationStructure::Align(size_t byteSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return AccelerationStructure_VK::Align(byteSize);)

#ifdef _WIN32
	return AccelerationStructure_DX12::Align(byteSize);
#else
	return 0;
#endif
}

void BottomLevelAS::SetTriangleGeometry(TriangleGeometry& triangles, Format vertexFormat, const VertexBufferView& vbv,
	const IndexBufferView* pIbv, GeometryFlag flags, const ResourceView* pTransform)
{
	auto strideIB = 0u;
	if (pIbv)
	{
		assert(pIbv->Format == Format::R32_UINT || pIbv->Format == Format::R16_UINT);
		strideIB = pIbv->Format == Format::R32_UINT ? sizeof(uint32_t) : sizeof(uint16_t);
	}

	triangles.Transform = pTransform ? pTransform->pResource->GetVirtualAddress() + pTransform->Offset : 0;
	triangles.IndexFormat = pIbv ? pIbv->Format : Format::UNKNOWN;
	triangles.VertexFormat = vertexFormat;
	triangles.IndexCount = pIbv ? pIbv->ByteSize / strideIB : 0;
	triangles.VertexCount = vbv.ByteSize / vbv.ByteStride;
	triangles.IndexBuffer = pIbv && pIbv->pResource ? pIbv->pResource->GetVirtualAddress() + pIbv->ByteOffset : 0;
	triangles.VertexBufferStart = vbv.pResource ? vbv.pResource->GetVirtualAddress() + vbv.ByteOffset : 0;
	triangles.VertexBufferStride = vbv.ByteStride;
}

void BottomLevelAS::SetTriangleGeometry(GeometryDesc& geometry, Format vertexFormat, const VertexBufferView& vbv,
	const IndexBufferView* pIbv, GeometryFlag flags, const ResourceView* pTransform)
{
	geometry.Type = GeometryType::TRIANGLES;
	geometry.Flags = flags;
	SetTriangleGeometry(geometry.Triangles, vertexFormat, vbv, pIbv, flags, pTransform);
}

void BottomLevelAS::SetAABBGeometry(GeometryDesc& geometry, const VertexBufferView& vbv, GeometryFlag flags)
{
	geometry.Type = GeometryType::PROCEDURAL_PRIMITIVE_AABBS;
	geometry.Flags = flags;
	geometry.AABBs.AABBCount = vbv.ByteSize / vbv.ByteStride;
	geometry.AABBs.AABBsStart = vbv.pResource ? vbv.pResource->GetVirtualAddress() + vbv.ByteOffset : 0;
	geometry.AABBs.AABBsStride = vbv.ByteStride;
}

void BottomLevelAS::SetOMMGeometry(GeometryDesc& geometry, const TriangleGeometry* pTriangles,
	const OMMLinkage* pOmmLinkage, GeometryFlag flags)
{
	geometry.Type = GeometryType::OMM_TRIANGLES;
	geometry.Flags = flags;
	geometry.OmmTriangles.pTriangles = pTriangles ? pTriangles : nullptr;
	geometry.OmmTriangles.pOmmLinkage = pOmmLinkage ? pOmmLinkage : nullptr;
}

void BottomLevelAS::SetGeometries(GeometryBuffer& geometries,
	uint32_t numGeometries, GeometryDesc* pGeometries)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(BottomLevelAS_VK::SetGeometries(geometries, numGeometries, pGeometries); return;)

#ifdef _WIN32
	BottomLevelAS_DX12::SetGeometries(geometries, numGeometries, pGeometries);
#endif
}

size_t BottomLevelAS::AlignTransform(size_t byteSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return BottomLevelAS_VK::AlignTransform(byteSize);)

#ifdef _WIN32
	return BottomLevelAS_DX12::AlignTransform(byteSize);
#else
	return 0;
#endif
}

size_t BottomLevelAS::AlignAABB(size_t byteSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return BottomLevelAS_VK::AlignAABB(byteSize);)

#ifdef _WIN32
	return BottomLevelAS_DX12::AlignAABB(byteSize);
#else
	return 0;
#endif
}

RayTracing::Device::uptr RayTracing::Device::MakeUnique()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<RayTracing::Device_VK>();)

#ifdef _WIN32
	return make_unique<RayTracing::Device_DX12>();
#else
	return nullptr;
#endif
}

RayTracing::Device::sptr RayTracing::Device::MakeShared()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<RayTracing::Device_VK>();)

#ifdef _WIN32
	return make_shared<RayTracing::Device_DX12>();
#else
	return nullptr;
#endif
}

BottomLevelAS::uptr BottomLevelAS::MakeUnique()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<BottomLevelAS_VK>();)

#ifdef _WIN32
	return make_unique<BottomLevelAS_DX12>();
#else
	return nullptr;
#endif
}

BottomLevelAS::sptr BottomLevelAS::MakeShared()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<BottomLevelAS_VK>();)

#ifdef _WIN32
	return make_shared<BottomLevelAS_DX12>();
#else
	return nullptr;
#endif
}

void TopLevelAS::SetInstance(InstanceDesc& instanceDesc, const BottomLevelAS* pBottomLevelAS, const float* transform,
	InstanceFlag flags, uint32_t instanceID, uint8_t instanceMask, uint32_t instanceContributionToHitGroupIndex)
{
	instanceDesc.pTransform = transform;
	instanceDesc.InstanceID = instanceID;
	instanceDesc.InstanceMask = instanceMask;
	instanceDesc.InstanceContributionToHitGroupIndex = instanceContributionToHitGroupIndex;
	instanceDesc.Flags = static_cast<uint8_t>(flags);
	instanceDesc.pBottomLevelAS = pBottomLevelAS;
}

void TopLevelAS::SetInstances(Device* pDevice, Buffer* pInstances, uint32_t numInstances,
	const InstanceDesc* pInstanceDescs, MemoryFlag memoryFlags, const wchar_t* instanceName)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(TopLevelAS_VK::SetInstances(pDevice, pInstances, numInstances, pInstanceDescs, memoryFlags, instanceName); return;)

#ifdef _WIN32
	TopLevelAS_DX12::SetInstances(pDevice, pInstances, numInstances, pInstanceDescs, memoryFlags, instanceName);
#endif
}

size_t TopLevelAS::AlignInstanceDesc(size_t byteSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return TopLevelAS_VK::AlignInstanceDesc(byteSize);)

#ifdef _WIN32
	return TopLevelAS_DX12::AlignInstanceDesc(byteSize);
#else
	return 0;
#endif
}

TopLevelAS::uptr TopLevelAS::MakeUnique()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<TopLevelAS_VK>();)

#ifdef _WIN32
	return make_unique<TopLevelAS_DX12>();
#else
	return nullptr;
#endif
}

TopLevelAS::sptr TopLevelAS::MakeShared()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<TopLevelAS_VK>();)

#ifdef _WIN32
	return make_shared<TopLevelAS_DX12>();
#else
	return nullptr;
#endif
}

void OpacityMicromapArray::SetOmmArray(GeometryBuffer& ommArrayDescs, uint32_t numOpacityMicromaps,
	const Desc* pOmmArrayDescs)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(OpacityMicromapArray_VK::SetOmmArray(ommArrayDescs, numOpacityMicromaps, pOmmArrayDescs); return;)

#ifdef _WIN32
	OpacityMicromapArray_DX12::SetOmmArray(ommArrayDescs, numOpacityMicromaps, pOmmArrayDescs);
#endif
}

void OpacityMicromapArray::SetOmmDescs(Device* pDevice, Buffer* pOMMDescsBuffer, uint32_t numOMMDescs,
	const OpacityMicromapDesc* pOMMDescs, MemoryFlag memoryFlags, const wchar_t* ommName)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(OpacityMicromapArray_VK::SetOmmDescs(pDevice, pOMMDescsBuffer, numOMMDescs, pOMMDescs, memoryFlags, ommName); return;)

#ifdef _WIN32
	OpacityMicromapArray_DX12::SetOmmDescs(pDevice, pOMMDescsBuffer, numOMMDescs, pOMMDescs, memoryFlags, ommName);
#endif
}

size_t OpacityMicromapArray::AlignOmmInput(size_t byteSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return OpacityMicromapArray_VK::AlignOmmInput(byteSize);)

#ifdef _WIN32
	return OpacityMicromapArray_DX12::AlignOmmInput(byteSize);
#else
	return 0;
#endif
}

size_t OpacityMicromapArray::AlignOmmDesc(size_t byteSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return OpacityMicromapArray_VK::AlignOmmDesc(byteSize);)

#ifdef _WIN32
	return OpacityMicromapArray_DX12::AlignOmmDesc(byteSize);
#else
	return 0;
#endif
}

OpacityMicromapArray::uptr OpacityMicromapArray::MakeUnique()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<OpacityMicromapArray_VK>();)

#ifdef _WIN32
	return make_unique<OpacityMicromapArray_DX12>();
#else
	return nullptr;
#endif
}

OpacityMicromapArray::sptr OpacityMicromapArray::MakeShared()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<OpacityMicromapArray_VK>();)

#ifdef _WIN32
	return make_shared<OpacityMicromapArray_DX12>();
#else
	return nullptr;
#endif
}

size_t ClusterLevelAS::Align(size_t byteSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return ClusterLevelAS_VK::Align(byteSize);)

#ifdef _WIN32
	return ClusterLevelAS_DX12::Align(byteSize);
#else
	return 0;
#endif
}

ClusterLevelAS::uptr ClusterLevelAS::MakeUnique()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<ClusterLevelAS_VK>();)

#ifdef _WIN32
	return make_unique<ClusterLevelAS_DX12>();
#else
	return nullptr;
#endif
}

ClusterLevelAS::sptr ClusterLevelAS::MakeShared()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<ClusterLevelAS_VK>();)

#ifdef _WIN32
	return make_shared<ClusterLevelAS_DX12>();
#else
	return nullptr;
#endif
}

size_t ClusterTemplate::Align(size_t byteSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return ClusterTemplate_VK::Align(byteSize);)

#ifdef _WIN32
	return ClusterTemplate_DX12::Align(byteSize);
#else
	return 0;
#endif
}

ClusterTemplate::uptr ClusterTemplate::MakeUnique()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<ClusterTemplate_VK>();)

#ifdef _WIN32
	return make_unique<ClusterTemplate_DX12>();
#else
	return nullptr;
#endif
}

ClusterTemplate::sptr ClusterTemplate::MakeShared()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<ClusterTemplate_VK>();)

#ifdef _WIN32
	return make_shared<ClusterTemplate_DX12>();
#else
	return nullptr;
#endif
}

size_t ClusterBottomLevelAS::Align(size_t byteSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return ClusterBottomLevelAS_VK::Align(byteSize);)

#ifdef _WIN32
	return ClusterBottomLevelAS_DX12::Align(byteSize);
#else
	return 0;
#endif
}

ClusterBottomLevelAS::uptr ClusterBottomLevelAS::MakeUnique()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<ClusterBottomLevelAS_VK>();)

#ifdef _WIN32
	return make_unique<ClusterBottomLevelAS_DX12>();
#else
	return nullptr;
#endif
}

ClusterBottomLevelAS::sptr ClusterBottomLevelAS::MakeShared()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<ClusterBottomLevelAS_VK>();)

#ifdef _WIN32
	return make_shared<ClusterBottomLevelAS_DX12>();
#else
	return nullptr;
#endif
}

size_t PartitionedTLAS::Align(size_t byteSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return PartitionedTLAS_VK::Align(byteSize);)

#ifdef _WIN32
	return PartitionedTLAS_DX12::Align(byteSize);
#else
	return 0;
#endif
}

PartitionedTLAS::uptr PartitionedTLAS::MakeUnique()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<PartitionedTLAS_VK>();)

#ifdef _WIN32
	return make_unique<PartitionedTLAS_DX12>();
#else
	return nullptr;
#endif
}

PartitionedTLAS::sptr PartitionedTLAS::MakeShared()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<PartitionedTLAS_VK>();)

#ifdef _WIN32
	return make_shared<PartitionedTLAS_DX12>();
#else
	return nullptr;
#endif
}

const void* ShaderRecord::GetShaderIdentifier(const Pipeline& pipeline, const wchar_t* shaderName)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return ShaderRecord_VK::GetShaderIdentifier(pipeline, shaderName);)

#ifdef _WIN32
	return ShaderRecord_DX12::GetShaderIdentifier(pipeline, shaderName);
#else
	return nullptr;
#endif
}

uint32_t ShaderRecord::GetShaderIdentifierSize(Device* pDevice)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return ShaderRecord_VK::GetShaderIdentifierSize(pDevice);)

#ifdef _WIN32
	return ShaderRecord_DX12::GetShaderIdentifierSize(pDevice);
#else
	return 0;
#endif
}

ShaderRecord::uptr ShaderRecord::MakeUnique(void* pShaderIdentifier, uint32_t shaderIdentifierSize,
	const void* pLocalDescriptorArgs, uint32_t localDescriptorArgSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<ShaderRecord_VK>(pShaderIdentifier, shaderIdentifierSize, pLocalDescriptorArgs, localDescriptorArgSize);)

#ifdef _WIN32
	return make_unique<ShaderRecord_DX12>(pShaderIdentifier, shaderIdentifierSize, pLocalDescriptorArgs, localDescriptorArgSize);
#else
	return nullptr;
#endif
}

ShaderRecord::sptr ShaderRecord::MakeShared(void* pShaderIdentifier, uint32_t shaderIdentifierSize,
	const void* pLocalDescriptorArgs, uint32_t localDescriptorArgSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<ShaderRecord_VK>(pShaderIdentifier, shaderIdentifierSize, pLocalDescriptorArgs, localDescriptorArgSize);)

#ifdef _WIN32
	return make_shared<ShaderRecord_DX12>(pShaderIdentifier, shaderIdentifierSize, pLocalDescriptorArgs, localDescriptorArgSize);
#else
	return nullptr;
#endif
}

ShaderRecord::uptr ShaderRecord::MakeUnique(Device* pDevice, const Pipeline& pipeline, const wchar_t* shaderName,
	const void* pLocalDescriptorArgs, uint32_t localDescriptorArgSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<ShaderRecord_VK>(pDevice, pipeline, shaderName, pLocalDescriptorArgs, localDescriptorArgSize);)

#ifdef _WIN32
	return make_unique<ShaderRecord_DX12>(pDevice, pipeline, shaderName, pLocalDescriptorArgs, localDescriptorArgSize);
#else
	return nullptr;
#endif
}

ShaderRecord::sptr ShaderRecord::MakeShared(Device* pDevice, const Pipeline& pipeline, const wchar_t* shaderName,
	const void* pLocalDescriptorArgs, uint32_t localDescriptorArgSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<ShaderRecord_VK>(pDevice, pipeline, shaderName, pLocalDescriptorArgs, localDescriptorArgSize);)

#ifdef _WIN32
	return make_shared<ShaderRecord_DX12>(pDevice, pipeline, shaderName, pLocalDescriptorArgs, localDescriptorArgSize);
#else
	return nullptr;
#endif
}

size_t ShaderRecord::Align(uint32_t byteSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return ShaderRecord_VK::Align(byteSize);)

#ifdef _WIN32
	return ShaderRecord_DX12::Align(byteSize);
#else
	return 0;
#endif
}

ShaderTable::uptr ShaderTable::MakeUnique()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<ShaderTable_VK>();)

#ifdef _WIN32
	return make_unique<ShaderTable_DX12>();
#else
	return nullptr;
#endif
}

ShaderTable::sptr ShaderTable::MakeShared()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<ShaderTable_VK>();)

#ifdef _WIN32
	return make_shared<ShaderTable_DX12>();
#else
	return nullptr;
#endif
}

size_t ShaderTable::Align(size_t byteSize)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return ShaderTable_VK::Align(byteSize);)

#ifdef _WIN32
	return ShaderTable_DX12::Align(byteSize);
#else
	return 0;
#endif
}

RayTracing::CommandList::uptr RayTracing::CommandList::MakeUnique()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<RayTracing::CommandList_VK>();)

#ifdef _WIN32
	return make_unique<RayTracing::CommandList_DX12>();
#else
	return nullptr;
#endif
}

RayTracing::CommandList::sptr RayTracing::CommandList::MakeShared()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<RayTracing::CommandList_VK>();)

#ifdef _WIN32
	return make_shared<RayTracing::CommandList_DX12>();
#else
	return nullptr;
#endif
}

RayTracing::CommandList::uptr RayTracing::CommandList::MakeUnique(XUSG::CommandList* pCommandList, RayTracing::Device* pDevice)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<RayTracing::CommandList_VK>(pCommandList, pDevice);)

#ifdef _WIN32
	return make_unique<RayTracing::CommandList_DX12>(pCommandList, pDevice);
#else
	return nullptr;
#endif
}

RayTracing::CommandList::sptr RayTracing::CommandList::MakeShared(XUSG::CommandList* pCommandList, RayTracing::Device* pDevice)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<RayTracing::CommandList_VK>(pCommandList, pDevice);)

#ifdef _WIN32
	return make_shared<RayTracing::CommandList_DX12>(pCommandList, pDevice);
#else
	return nullptr;
#endif
}

RayTracing::PipelineLayout::uptr RayTracing::PipelineLayout::MakeUnique()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<RayTracing::PipelineLayout_VK>();)

#ifdef _WIN32
	return make_unique<RayTracing::PipelineLayout_DX12>();
#else
	return nullptr;
#endif
}

RayTracing::PipelineLayout::sptr RayTracing::PipelineLayout::MakeShared()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<RayTracing::PipelineLayout_VK>();)

#ifdef _WIN32
	return make_shared<RayTracing::PipelineLayout_DX12>();
#else
	return nullptr;
#endif
}

RayTracing::State::uptr RayTracing::State::MakeUnique()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<RayTracing::State_VK>();)

#ifdef _WIN32
	return make_unique<RayTracing::State_DX12>();
#else
	return nullptr;
#endif
}

RayTracing::State::sptr RayTracing::State::MakeShared()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<RayTracing::State_VK>();)

#ifdef _WIN32
	return make_shared<RayTracing::State_DX12>();
#else
	return nullptr;
#endif
}

RayTracing::PipelineLib::uptr RayTracing::PipelineLib::MakeUnique()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<RayTracing::PipelineLib_VK>();)

#ifdef _WIN32
	return make_unique<RayTracing::PipelineLib_DX12>();
#else
	return nullptr;
#endif
}

RayTracing::PipelineLib::sptr RayTracing::PipelineLib::MakeShared()
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<RayTracing::PipelineLib_VK>();)

#ifdef _WIN32
	return make_shared<RayTracing::PipelineLib_DX12>();
#else
	return nullptr;
#endif
}

RayTracing::PipelineLib::uptr RayTracing::PipelineLib::MakeUnique(Device* pDevice)
{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_unique<RayTracing::PipelineLib_VK>(pDevice);)

#ifdef _WIN32
	return make_unique<RayTracing::PipelineLib_DX12>(pDevice);
#else
	return nullptr;
#endif
}

RayTracing::PipelineLib::sptr RayTracing::PipelineLib::MakeShared(Device* pDevice)
	{
	XUSG::Device::LockApi();
	XUSG_IF_VK(return make_shared<RayTracing::PipelineLib_VK>(pDevice);)

#ifdef _WIN32
	return make_shared<RayTracing::PipelineLib_DX12>(pDevice);
#else
	return nullptr;
#endif
}
