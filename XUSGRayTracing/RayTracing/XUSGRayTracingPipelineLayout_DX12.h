//--------------------------------------------------------------------------------------
// Copyright (c) XU, Tianchen. All rights reserved.
//--------------------------------------------------------------------------------------

#pragma once

#include "XUSGRayTracing.h"

#ifdef _WIN32
namespace XUSG
{
	namespace RayTracing
	{
		class PipelineLayout_DX12 :
			public virtual PipelineLayout,
			public virtual Util::PipelineLayout_DX12
		{
		public:
			PipelineLayout_DX12();
			virtual ~PipelineLayout_DX12();

			XUSG::PipelineLayout CreatePipelineLayout(Device* pDevice, PipelineLayoutLib* pPipelineLayoutLib,
				PipelineLayoutFlag flags, const wchar_t* name = nullptr);
			XUSG::PipelineLayout GetPipelineLayout(Device* pDevice, PipelineLayoutLib* pPipelineLayoutLib,
				PipelineLayoutFlag flags, const wchar_t* name = nullptr);

		protected:
			void convertToRootParam1_0(D3D12_ROOT_PARAMETER& rootParam,
				std::vector<D3D12_DESCRIPTOR_RANGE>& descriptorRanges,
				const D3D12_ROOT_PARAMETER1& rootParam1);
		};
	}
}
#endif
