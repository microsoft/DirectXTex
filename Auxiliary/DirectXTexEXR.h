//--------------------------------------------------------------------------------------
// File: DirectXTexEXR.h
//
// DirectXTex Auxilary functions for using the OpenEXR library
//
// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
//--------------------------------------------------------------------------------------

#pragma once

#include "DirectXTex.h"

namespace DirectX
{
    enum EXR_FLAGS : uint32_t
    {
        EXR_FLAGS_NONE = 0,

        EXR_FLAGS_DATA_WINDOW = 0x1,
        // Returns the data window, ignoring the display window (the image is the display window by default)

        EXR_FLAGS_SQUARE_PIXELS = 0x2,
        // Resizes images with a non-square pixel aspect ratio so the result has square pixels

        EXR_FLAGS_ALLOW_LARGE_FILES = 0x1000000,
        // Allows a display window or resized image larger than 16384 in either dimension
    };

    DIRECTX_TEX_API HRESULT __cdecl GetMetadataFromEXRFile(_In_z_ const wchar_t* szFile, _Out_ TexMetadata& metadata);

    DIRECTX_TEX_API HRESULT __cdecl GetMetadataFromEXRFile(_In_z_ const wchar_t* szFile, EXR_FLAGS flags, _Out_ TexMetadata& metadata);

    DIRECTX_TEX_API HRESULT __cdecl LoadFromEXRMemory(_In_reads_bytes_(size) const uint8_t* pSource,
        _In_ size_t                                                                         size,
        _Out_opt_ TexMetadata*                                                              metadata,
        _Out_ ScratchImage&                                                                 image);

    DIRECTX_TEX_API HRESULT __cdecl
    LoadFromEXRFile(_In_z_ const wchar_t* szFile, _Out_opt_ TexMetadata* metadata, _Out_ ScratchImage& image);

    DIRECTX_TEX_API HRESULT __cdecl LoadFromEXRMemory(_In_reads_bytes_(size) const uint8_t* pSource,
        _In_ size_t                                                                         size,
        EXR_FLAGS                                                                           flags,
        _Out_opt_ TexMetadata*                                                              metadata,
        _Out_ ScratchImage&                                                                 image);

    DIRECTX_TEX_API HRESULT __cdecl
    LoadFromEXRFile(_In_z_ const wchar_t* szFile, EXR_FLAGS flags, _Out_opt_ TexMetadata* metadata, _Out_ ScratchImage& image);

    DIRECTX_TEX_API HRESULT __cdecl SaveToEXRFile(_In_ const Image& image, _In_z_ const wchar_t* szFile);

#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-dynamic-exception-spec"
#pragma clang diagnostic ignored "-Wextra-semi-stmt"
#endif

    DEFINE_ENUM_FLAG_OPERATORS(EXR_FLAGS);

#ifdef __clang__
#pragma clang diagnostic pop
#endif
} // namespace DirectX
