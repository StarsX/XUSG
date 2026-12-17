cmake_minimum_required(VERSION 3.16)
project(XUSG LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Vulkan REQUIRED)
if(Vulkan_INCLUDE_DIR)
	set(_vulkan_core "${Vulkan_INCLUDE_DIR}/vulkan/vulkan_core.h")
else()
	list(GET Vulkan_INCLUDE_DIRS 0 _vulkan_inc)
	set(_vulkan_core "${_vulkan_inc}/vulkan/vulkan_core.h")
endif()
file(READ "${_vulkan_core}" _vulkan_core_text)
string(REGEX MATCH "#define[ \t]+VK_HEADER_VERSION[ \t]+([0-9]+)" _vulkan_header_match "${_vulkan_core_text}")
if(NOT CMAKE_MATCH_1 OR CMAKE_MATCH_1 LESS 370)
	message(FATAL_ERROR "Vulkan headers must be 1.4.370 or newer (VK_HEADER_VERSION >= 370). Found ${CMAKE_MATCH_1}. Set Vulkan_INCLUDE_DIR to a newer SDK.")
endif()
find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(XCB REQUIRED IMPORTED_TARGET xcb)
find_path(DIRECTX_MATH_INCLUDE NAMES DirectXMath.h REQUIRED)

set(SAL_H_URL https://raw.githubusercontent.com/dotnet/runtime/main/src/coreclr/pal/inc/rt/sal.h)
set(SAL_H_SHA512 8085f67bfa4ce01ae89461cadf72454a9552fde3f08b2dcc3de36b9830e29ce7a6192800f8a5cb2a66af9637be0017e85719826a4cfdade508ae97f319e0ee8e)
set(SAL_H_DIR ${CMAKE_BINARY_DIR}/sal)
if(NOT EXISTS ${SAL_H_DIR}/sal.h)
	file(MAKE_DIRECTORY ${SAL_H_DIR})
	message(STATUS "Downloading sal.h for DirectXMath")
	file(DOWNLOAD ${SAL_H_URL} ${SAL_H_DIR}/sal.h EXPECTED_HASH SHA512=${SAL_H_SHA512} SHOW_PROGRESS STATUS SAL_DOWNLOAD_STATUS)
	list(GET SAL_DOWNLOAD_STATUS 0 SAL_DOWNLOAD_CODE)
	if(NOT SAL_DOWNLOAD_CODE EQUAL 0)
		list(GET SAL_DOWNLOAD_STATUS 1 SAL_DOWNLOAD_MESSAGE)
		message(FATAL_ERROR "Failed to download ${SAL_H_URL}: ${SAL_DOWNLOAD_MESSAGE}")
	endif()
endif()
set(DXC_LINUX_TAG v1.10.2611)
set(DXC_LINUX_ARCHIVE linux_dxc_2026_11_25.x86_x64.tar.gz)
set(DXC_LINUX_URL https://github.com/microsoft/DirectXShaderCompiler/releases/download/${DXC_LINUX_TAG}/${DXC_LINUX_ARCHIVE})
set(DXC_LINUX_SHA512 d0c7ac5f97c9f15fe0862b01bb9863baec27d62f8a22fface79808999ff084107e55581c1bbb84f2b62e7d4a5779c5da9e33b84bb8390cd69071ce05ae4aa6b7)
set(DXC_LINUX_ROOT ${CMAKE_BINARY_DIR}/dxc-linux)

if(DXC MATCHES "\\.[Ee][Xx][Ee]$" OR NOT EXISTS "${DXC}")
	set(DXC_LINUX_TGZ ${CMAKE_BINARY_DIR}/${DXC_LINUX_ARCHIVE})
	if(NOT EXISTS ${DXC_LINUX_ROOT}/bin/dxc)
		message(STATUS "Downloading Linux dxc ${DXC_LINUX_TAG}")
		file(DOWNLOAD ${DXC_LINUX_URL} ${DXC_LINUX_TGZ} EXPECTED_HASH SHA512=${DXC_LINUX_SHA512} SHOW_PROGRESS STATUS DXC_DOWNLOAD_STATUS)
		list(GET DXC_DOWNLOAD_STATUS 0 DXC_DOWNLOAD_CODE)
		if(NOT DXC_DOWNLOAD_CODE EQUAL 0)
			list(GET DXC_DOWNLOAD_STATUS 1 DXC_DOWNLOAD_MESSAGE)
			message(FATAL_ERROR "Failed to download ${DXC_LINUX_URL}: ${DXC_DOWNLOAD_MESSAGE}")
		endif()
		file(MAKE_DIRECTORY ${DXC_LINUX_ROOT})
		execute_process(COMMAND ${CMAKE_COMMAND} -E tar xf ${DXC_LINUX_TGZ} WORKING_DIRECTORY ${DXC_LINUX_ROOT} COMMAND_ERROR_IS_FATAL ANY)
	endif()
	set(DXC ${DXC_LINUX_ROOT}/bin/dxc CACHE FILEPATH "Linux dxc" FORCE)
	set(DXC_COMMAND ${CMAKE_COMMAND} -E env "LD_LIBRARY_PATH=${DXC_LINUX_ROOT}/lib" ${DXC})
else()
	set(DXC_COMMAND ${DXC})
endif()

set(XUSG_SHADER_DIR ${CMAKE_BINARY_DIR}/shaders)
set(XUSG_SHADER_HEADERS)
foreach(hlsl
	${CMAKE_SOURCE_DIR}/XUSG/Shaders/CSSHCubeMap.hlsl
	${CMAKE_SOURCE_DIR}/XUSG/Shaders/CSSHSum.hlsl
	${CMAKE_SOURCE_DIR}/XUSG/Shaders/CSSHNormalize.hlsl)
	get_filename_component(shader_name ${hlsl} NAME_WE)
	set(shader_spv ${XUSG_SHADER_DIR}/${shader_name}Spv.h)
	add_custom_command(
		OUTPUT ${shader_spv}
		COMMAND ${CMAKE_COMMAND} -E make_directory ${XUSG_SHADER_DIR}
		COMMAND ${DXC_COMMAND} -spirv -T cs_6_2 -E main -fspv-target-env=vulkan1.1 -Zpc
			-fvk-use-dx-layout -fvk-use-dx-position-w -enable-16bit-types
			-I ${CMAKE_SOURCE_DIR}/XUSG/Shaders -I ${CMAKE_SOURCE_DIR}/XUSG/Advanced
			-Fh ${shader_spv} -Vn ${shader_name}Spv ${hlsl}
		DEPENDS ${hlsl}
		VERBATIM)
	list(APPEND XUSG_SHADER_HEADERS ${shader_spv})
endforeach()
foreach(hlsl
	${CMAKE_SOURCE_DIR}/XUSG-EZ/Shaders/CSBlit2D.hlsl
	${CMAKE_SOURCE_DIR}/XUSG-EZ/Shaders/CSBlit3D.hlsl)
	get_filename_component(shader_name ${hlsl} NAME_WE)
	set(shader_spv ${XUSG_SHADER_DIR}/${shader_name}Spv.h)
	add_custom_command(
		OUTPUT ${shader_spv}
		COMMAND ${CMAKE_COMMAND} -E make_directory ${XUSG_SHADER_DIR}
		COMMAND ${DXC_COMMAND} -spirv -T cs_6_0 -E main -fspv-target-env=vulkan1.1 -Zpc
			-fvk-use-dx-layout -fvk-use-dx-position-w -D XUSG_SPIRV=1
			-I ${CMAKE_SOURCE_DIR}/XUSG/Advanced
			-Fh ${shader_spv} -Vn ${shader_name}Spv ${hlsl}
		DEPENDS ${hlsl}
		VERBATIM)
	list(APPEND XUSG_SHADER_HEADERS ${shader_spv})
endforeach()
add_custom_target(XUSGShaders DEPENDS ${XUSG_SHADER_HEADERS})

set(XUSG_ROOT ${CMAKE_SOURCE_DIR}/XUSG)
set(XUSG_BIN ${CMAKE_SOURCE_DIR}/Bin)

add_library(XUSG SHARED
	${XUSG_ROOT}/Advanced/XUSGDescriptorSpace.cpp
	${XUSG_ROOT}/Advanced/XUSGDDSLoader.cpp
	${XUSG_ROOT}/Advanced/XUSGHalton.cpp
	${XUSG_ROOT}/Advanced/XUSGSphericalHarmonics.cpp
	${XUSG_ROOT}/Core/XUSG.cpp
	${XUSG_ROOT}/Core/XUSGBlend.cpp
	${XUSG_ROOT}/Core/XUSGDepthStencil.cpp
	${XUSG_ROOT}/Core/XUSGInputLayout.cpp
	${XUSG_ROOT}/Core/XUSGRasterizer.cpp
	${XUSG_ROOT}/Core/XUSGSampler.cpp
	${XUSG_ROOT}/Core/XUSG_VK.cpp
	${XUSG_ROOT}/Core/XUSGEnum_VK.cpp
	${XUSG_ROOT}/Core/XUSGCommand_VK.cpp
	${XUSG_ROOT}/Core/XUSGDescriptor_VK.cpp
	${XUSG_ROOT}/Core/XUSGPipelineLayout_VK.cpp
	${XUSG_ROOT}/Core/XUSGResource_VK.cpp
	${XUSG_ROOT}/Core/XUSGReflector_VK.cpp
	${XUSG_ROOT}/Core/XUSGShader_VK.cpp
	${XUSG_ROOT}/Core/XUSGGraphicsState_VK.cpp
	${XUSG_ROOT}/Core/XUSGComputeState_VK.cpp
	${XUSG_ROOT}/Ultimate/XUSGUltimate.cpp
	${XUSG_ROOT}/Ultimate/XUSGUltimate_VK.cpp
	${XUSG_ROOT}/Ultimate/XUSGPipelineState_VK.cpp
	${XUSG_ROOT}/Ultimate/XUSGGenericState_VK.cpp)
target_link_libraries(XUSG PRIVATE Vulkan::Vulkan PkgConfig::XCB Threads::Threads)

add_library(XUSGRayTracing SHARED
	${CMAKE_SOURCE_DIR}/XUSGRayTracing/RayTracing/XUSGRayTracing.cpp
	${CMAKE_SOURCE_DIR}/XUSGRayTracing/RayTracing/XUSGRayTracing_VK.cpp
	${CMAKE_SOURCE_DIR}/XUSGRayTracing/RayTracing/XUSGAccelerationStructure_VK.cpp
	${CMAKE_SOURCE_DIR}/XUSGRayTracing/RayTracing/XUSGCluster_VK.cpp
	${CMAKE_SOURCE_DIR}/XUSGRayTracing/RayTracing/XUSGShaderTable_VK.cpp
	${CMAKE_SOURCE_DIR}/XUSGRayTracing/RayTracing/XUSGRayTracingCommand_VK.cpp
	${CMAKE_SOURCE_DIR}/XUSGRayTracing/RayTracing/XUSGRayTracingPipelineLayout_VK.cpp
	${CMAKE_SOURCE_DIR}/XUSGRayTracing/RayTracing/XUSGRayTracingState_VK.cpp)
target_link_libraries(XUSGRayTracing PRIVATE XUSG Vulkan::Vulkan)

add_library(XUSG-EZ SHARED
	${CMAKE_SOURCE_DIR}/XUSG-EZ/XUSG-EZ.cpp
	${CMAKE_SOURCE_DIR}/XUSG-EZ/XUSG-EZ_Impl.cpp
	${CMAKE_SOURCE_DIR}/XUSG-EZ/XUSGRayTracing-EZ.cpp
	${CMAKE_SOURCE_DIR}/XUSG-EZ/XUSGRayTracing-EZ_Impl.cpp
	${CMAKE_SOURCE_DIR}/XUSG-EZ/XUSGUltimate-EZ.cpp
	${CMAKE_SOURCE_DIR}/XUSG-EZ/XUSGUltimate-EZ_Impl.cpp)
target_link_libraries(XUSG-EZ PRIVATE XUSG XUSGRayTracing Vulkan::Vulkan)

target_compile_options(XUSG PRIVATE -include ${XUSG_ROOT}/LinuxPch.h)
target_compile_options(XUSGRayTracing PRIVATE -include ${CMAKE_SOURCE_DIR}/XUSGRayTracing/LinuxPch.h)
target_compile_options(XUSG-EZ PRIVATE -include ${CMAKE_SOURCE_DIR}/XUSG-EZ/LinuxPch.h)

foreach(target XUSG XUSGRayTracing XUSG-EZ)
	add_dependencies(${target} XUSGShaders)
	target_compile_options(${target} PRIVATE
		-Wno-unknown-pragmas
		-Wno-changes-meaning)
	target_include_directories(${target} PRIVATE
		${SAL_H_DIR}
		${DIRECTX_MATH_INCLUDE}
		${XUSG_SHADER_DIR}
		${XUSG_ROOT}
		${XUSG_ROOT}/Common
		${XUSG_ROOT}/Advanced
		${CMAKE_SOURCE_DIR}/XUSGRayTracing)
	target_link_options(${target} PRIVATE LINKER:--no-undefined)
	set_target_properties(${target} PROPERTIES
		PREFIX ""
		LIBRARY_OUTPUT_DIRECTORY ${XUSG_BIN}
		RUNTIME_OUTPUT_DIRECTORY ${XUSG_BIN}
		BUILD_RPATH "$ORIGIN"
		INSTALL_RPATH "$ORIGIN")
endforeach()
