//--------------------------------------------------------------------------------------
// File: DirectXTexEXR.cpp
//
// DirectXTex Auxilary functions for using the OpenEXR library
//
// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
//--------------------------------------------------------------------------------------

#include "DirectXTexP.h"

#include "DirectXTexEXR.h"

#include <DirectXPackedVector.h>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>

//
// Requires the OpenEXR library <http://www.openexr.com/> and its dependencies.
//

#ifdef __clang__
#pragma clang diagnostic ignored "-Wswitch-enum"

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#pragma clang diagnostic ignored "-Wdeprecated-dynamic-exception-spec"
#pragma clang diagnostic ignored "-Wfloat-equal"
#pragma clang diagnostic ignored "-Wimplicit-int-conversion"
#pragma clang diagnostic ignored "-Wlanguage-extension-token"
#pragma clang diagnostic ignored "-Wold-style-cast"
#pragma clang diagnostic ignored "-Wreserved-id-macro"
#pragma clang diagnostic ignored "-Wshadow-field-in-constructor"
#pragma clang diagnostic ignored "-Wsign-conversion"
#pragma clang diagnostic ignored "-Wzero-as-null-pointer-constant"
#endif

#pragma warning(push)
#pragma warning(disable : 4244 4996)
#include <ImfRgbaFile.h>
#include <ImfIO.h>

// https://openexr.com/en/latest/PortingGuide.html
#include <OpenEXRConfig.h>
#pragma warning(pop)

#define COMBINED_OPENEXR_VERSION ((10000 * OPENEXR_VERSION_MAJOR) + (100 * OPENEXR_VERSION_MINOR) + OPENEXR_VERSION_PATCH)

#ifdef __clang__
#pragma clang diagnostic pop
#endif

static_assert(sizeof(Imf::Rgba) == 8, "Mismatch size");

using namespace DirectX;
using PackedVector::XMHALF4;

namespace
{
    class InputStream : public Imf::IStream
    {
    public:
        InputStream(uint8_t const* data, size_t size)
            : IStream("InputStream"),
              m_DataPtr(data),
              m_DataSize(size),
              m_Position(0)
        {}

        bool read(char c[], int n) override
        {
            if (n < 0 || m_Position + n > m_DataSize)
            {
                throw std::out_of_range("Read request is out of range");
            }

            memcpy(c, m_DataPtr + m_Position, n);
            m_Position += n;

            return m_Position < m_DataSize;
        }

        uint64_t tellg() override { return m_Position; }

        void seekg(uint64_t pos) override
        {
            if (pos > static_cast<uint64_t>(m_DataSize))
            {
                throw std::out_of_range("Seek position is out of range");
            }

            m_Position = static_cast<size_t>(pos);
        }

#if COMBINED_OPENEXR_VERSION > 30300
        int64_t read(void* buf, uint64_t sz, uint64_t offset) override { return Imf::IStream::read(buf, sz, offset); }
#endif

    private:
        uint8_t const* m_DataPtr;
        size_t         m_DataSize;
        size_t         m_Position;
    };

#ifdef _WIN32
    class com_exception : public std::exception
    {
    public:
        com_exception(HRESULT hr) noexcept
            : result(hr)
        {}

        char const* what() const noexcept override
        {
            static char s_str[64] = {};
            sprintf_s(s_str, "Failure with HRESULT of %08X", static_cast<unsigned int>(result));
            return s_str;
        }

        HRESULT get_result() const noexcept { return result; }

    private:
        HRESULT result;
    };

    class InputFileStream : public Imf::IStream
    {
    public:
        InputFileStream(HANDLE hFile, char const fileName[])
            : IStream(fileName),
              m_hFile(hFile)
        {
            const LARGE_INTEGER dist = {};
            LARGE_INTEGER       result;
            if (!SetFilePointerEx(m_hFile, dist, &result, FILE_END))
            {
                throw com_exception(HRESULT_FROM_WIN32(GetLastError()));
            }

            m_EOF = result.QuadPart;

            if (!SetFilePointerEx(m_hFile, dist, nullptr, FILE_BEGIN))
            {
                throw com_exception(HRESULT_FROM_WIN32(GetLastError()));
            }
        }

        InputFileStream(InputFileStream const&)            = delete;
        InputFileStream& operator=(InputFileStream const&) = delete;

        InputFileStream(InputFileStream&&)            = delete;
        InputFileStream& operator=(InputFileStream&&) = delete;

        bool read(char c[], int n) override
        {
            DWORD bytesRead;
            if (!ReadFile(m_hFile, c, static_cast<DWORD>(n), &bytesRead, nullptr))
            {
                throw com_exception(HRESULT_FROM_WIN32(GetLastError()));
            }

            const LARGE_INTEGER dist = {};
            LARGE_INTEGER       result;
            if (!SetFilePointerEx(m_hFile, dist, &result, FILE_CURRENT))
            {
                throw com_exception(HRESULT_FROM_WIN32(GetLastError()));
            }

            return result.QuadPart >= m_EOF;
        }

        uint64_t tellg() override
        {
            const LARGE_INTEGER dist = {};
            LARGE_INTEGER       result;
            if (!SetFilePointerEx(m_hFile, dist, &result, FILE_CURRENT))
            {
                throw com_exception(HRESULT_FROM_WIN32(GetLastError()));
            }
            return static_cast<uint64_t>(result.QuadPart);
        }

        void seekg(uint64_t pos) override
        {
            LARGE_INTEGER dist;
            dist.QuadPart = static_cast<LONGLONG>(pos);
            if (!SetFilePointerEx(m_hFile, dist, nullptr, FILE_BEGIN))
            {
                throw com_exception(HRESULT_FROM_WIN32(GetLastError()));
            }
        }

        void clear() override { SetLastError(0); }

#if COMBINED_OPENEXR_VERSION > 30300
        int64_t read(void* buf, uint64_t sz, uint64_t offset) override { return Imf::IStream::read(buf, sz, offset); }
#endif

    private:
        HANDLE   m_hFile;
        LONGLONG m_EOF;
    };

    class OutputFileStream : public Imf::OStream
    {
    public:
        OutputFileStream(HANDLE hFile, char const fileName[])
            : OStream(fileName),
              m_hFile(hFile)
        {}

        OutputFileStream(OutputFileStream const&)            = delete;
        OutputFileStream& operator=(OutputFileStream const&) = delete;

        OutputFileStream(OutputFileStream&&)            = delete;
        OutputFileStream& operator=(OutputFileStream&&) = delete;

        void write(char const c[], int n) override
        {
            DWORD bytesWritten;
            if (!WriteFile(m_hFile, c, static_cast<DWORD>(n), &bytesWritten, nullptr))
            {
                throw com_exception(HRESULT_FROM_WIN32(GetLastError()));
            }
        }

        uint64_t tellp() override
        {
            const LARGE_INTEGER dist = {};
            LARGE_INTEGER       result;
            if (!SetFilePointerEx(m_hFile, dist, &result, FILE_CURRENT))
            {
                throw com_exception(HRESULT_FROM_WIN32(GetLastError()));
            }
            return static_cast<uint64_t>(result.QuadPart);
        }

        void seekp(uint64_t pos) override
        {
            LARGE_INTEGER dist;
            dist.QuadPart = static_cast<LONGLONG>(pos);
            if (!SetFilePointerEx(m_hFile, dist, nullptr, FILE_BEGIN))
            {
                throw com_exception(HRESULT_FROM_WIN32(GetLastError()));
            }
        }

    private:
        HANDLE m_hFile;
    };
#endif // _WIN32

    //-------------------------------------------------------------------------------------
    // Load
    //-------------------------------------------------------------------------------------
    template<typename StreamType>
    HRESULT LoadFromEXRCommon(StreamType stream, _Out_opt_ TexMetadata* metadata, ScratchImage& image)
    {
        image.Release();

        if (metadata)
        {
            memset(metadata, 0, sizeof(TexMetadata));
        }

        HRESULT hr = S_OK;

        try
        {
            Imf::RgbaInputFile file(stream);

            auto const dw = file.dataWindow();

            // Compute the extents in 64-bit so a hostile data window can't overflow
            int64_t const width64  = int64_t(dw.max.x) - int64_t(dw.min.x) + 1;
            int64_t const height64 = int64_t(dw.max.y) - int64_t(dw.min.y) + 1;

            if (width64 < 1 || height64 < 1 || width64 > INT32_MAX || height64 > INT32_MAX)
                return E_FAIL;

            int const width     = static_cast<int>(width64);
            int       height    = static_cast<int>(height64);
            size_t    arraySize = 1;

            if (file.header().find("envmap") != file.header().end())
            {
                // Only treat as a cubemap if the data window is exactly six square faces,
                // otherwise readPixels would write more rows than we allocate below.
                if ((height % 6) == 0 && width == height / 6)
                {
                    height    = width;
                    arraySize = 6;
                }
            }

            if (metadata)
            {
                metadata->width  = static_cast<size_t>(width);
                metadata->height = static_cast<size_t>(height);
                metadata->depth = metadata->mipLevels = 1;
                metadata->arraySize                   = arraySize;
                metadata->format                      = DXGI_FORMAT_R16G16B16A16_FLOAT;
                metadata->dimension                   = TEX_DIMENSION_TEXTURE2D;
            }

            hr = image.Initialize2D(DXGI_FORMAT_R16G16B16A16_FLOAT, static_cast<size_t>(width), static_cast<size_t>(height), arraySize, 1u);

            if (FAILED(hr))
                return hr;

            // The frame buffer base is offset by the data window origin. This must be computed
            // in 64-bit as 'dw.min.y * width' overflows int for data windows with a large offset.
            int64_t const baseOffset = int64_t(dw.min.x) + int64_t(dw.min.y) * int64_t(width);
            if (static_cast<int64_t>(static_cast<ptrdiff_t>(baseOffset)) != baseOffset)
            {
                image.Release();
                return HRESULT_E_ARITHMETIC_OVERFLOW;
            }

            file.setFrameBuffer(reinterpret_cast<Imf::Rgba*>(image.GetPixels()) - static_cast<ptrdiff_t>(baseOffset),
                1,
                static_cast<size_t>(width));
            file.readPixels(dw.min.y, dw.max.y);
        }
#ifdef _WIN32
        catch (com_exception const& exc)
        {
#ifdef _DEBUG
            OutputDebugStringA(exc.what());
#endif
            hr = exc.get_result();
        }
#endif
#if defined(_WIN32) && defined(_DEBUG)
        catch (std::exception const& exc)
        {
            OutputDebugStringA(exc.what());
            hr = E_FAIL;
        }
#else
        catch (std::exception const&)
        {
            hr = E_FAIL;
        }
#endif
        catch (...)
        {
            hr = E_UNEXPECTED;
        }

        if (FAILED(hr))
        {
            image.Release();
        }

        return hr;
    }
} // namespace

//=====================================================================================
// Entry-points
//=====================================================================================

//-------------------------------------------------------------------------------------
// Obtain metadata from EXR file on disk
//-------------------------------------------------------------------------------------
_Use_decl_annotations_ HRESULT DirectX::GetMetadataFromEXRFile(wchar_t const* szFile, TexMetadata& metadata)
{
    if (!szFile)
        return E_INVALIDARG;

#ifdef _WIN32
    std::string fileName;
    int const   nameLength = WideCharToMultiByte(CP_UTF8, 0, szFile, -1, nullptr, 0, nullptr, nullptr);
    if (nameLength > 0)
    {
        fileName.resize(static_cast<size_t>(nameLength));
        int const result = WideCharToMultiByte(CP_UTF8, 0, szFile, -1, fileName.data(), nameLength, nullptr, nullptr);
        if (result <= 0)
        {
            fileName.clear();
        }
    }

    ScopedHandle hFile(safe_handle(CreateFile2(szFile, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, nullptr)));
    if (!hFile)
    {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    InputFileStream stream(hFile.get(), fileName.c_str());
#else
    std::wstring wFileName(szFile);
    std::string  fileName(wFileName.cbegin(), wFileName.cend());
#endif

    HRESULT hr = S_OK;

    try
    {
#ifdef _WIN32
        Imf::RgbaInputFile file(stream);
#else
        Imf::RgbaInputFile file(fileName.c_str());
#endif

        auto const dw = file.dataWindow();

        int64_t const width64  = int64_t(dw.max.x) - int64_t(dw.min.x) + 1;
        int64_t const height64 = int64_t(dw.max.y) - int64_t(dw.min.y) + 1;

        if (width64 < 1 || height64 < 1 || width64 > INT32_MAX || height64 > INT32_MAX)
            return E_FAIL;

        int const width     = static_cast<int>(width64);
        int       height    = static_cast<int>(height64);
        size_t    arraySize = 1;

        if (file.header().find("envmap") != file.header().end())
        {
            if ((height % 6) == 0 && width == height / 6)
            {
                height    = width;
                arraySize = 6;
            }
        }

        metadata        = {};
        metadata.width  = static_cast<size_t>(width);
        metadata.height = static_cast<size_t>(height);
        metadata.depth = metadata.mipLevels = 1;
        metadata.arraySize                  = arraySize;
        metadata.format                     = DXGI_FORMAT_R16G16B16A16_FLOAT;
        metadata.dimension                  = TEX_DIMENSION_TEXTURE2D;
    }
#ifdef _WIN32
    catch (com_exception const& exc)
    {
#ifdef _DEBUG
        OutputDebugStringA(exc.what());
#endif
        hr = exc.get_result();
    }
#endif
#if defined(_WIN32) && defined(_DEBUG)
    catch (std::exception const& exc)
    {
        OutputDebugStringA(exc.what());
        hr = E_FAIL;
    }
#else
    catch (std::exception const&)
    {
        hr = E_FAIL;
    }
#endif
    catch (...)
    {
        hr = E_UNEXPECTED;
    }

    return hr;
}

//-------------------------------------------------------------------------------------
// Load a EXR file from memory
//-------------------------------------------------------------------------------------
_Use_decl_annotations_ HRESULT DirectX::LoadFromEXRMemory(uint8_t const* pSource, size_t size, TexMetadata* metadata, ScratchImage& image)
{
    if (!pSource || !size)
        return E_INVALIDARG;

    return LoadFromEXRCommon(InputStream(pSource, size), metadata, image);
}

//-------------------------------------------------------------------------------------
// Load a EXR file from disk
//-------------------------------------------------------------------------------------
_Use_decl_annotations_ HRESULT DirectX::LoadFromEXRFile(wchar_t const* szFile, TexMetadata* metadata, ScratchImage& image)
{
    if (!szFile)
        return E_INVALIDARG;

#ifdef _WIN32
    std::string fileName;
    int const   nameLength = WideCharToMultiByte(CP_UTF8, 0, szFile, -1, nullptr, 0, nullptr, nullptr);
    if (nameLength > 0)
    {
        fileName.resize(static_cast<size_t>(nameLength));
        int const result = WideCharToMultiByte(CP_UTF8, 0, szFile, -1, fileName.data(), nameLength, nullptr, nullptr);
        if (result <= 0)
        {
            fileName.clear();
        }
    }

    ScopedHandle hFile(safe_handle(CreateFile2(szFile, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, nullptr)));
    if (!hFile)
    {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    return LoadFromEXRCommon(InputFileStream(hFile.get(), fileName.c_str()), metadata, image);
#else
    std::wstring wFileName(szFile);
    std::string  fileName(wFileName.cbegin(), wFileName.cend());
    return LoadFromEXRCommon(fileName.c_str(), metadata, image);
#endif
}

//-------------------------------------------------------------------------------------
// Save a EXR file to disk
//-------------------------------------------------------------------------------------
_Use_decl_annotations_ HRESULT DirectX::SaveToEXRFile(Image const& image, wchar_t const* szFile)
{
    if (!szFile)
        return E_INVALIDARG;

    if (!image.pixels)
        return E_POINTER;

    if (image.width > INT32_MAX || image.height > INT32_MAX)
        return /* HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED) */ static_cast<HRESULT>(0x80070032L);

    switch (image.format)
    {
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
        if ((image.rowPitch % 8) > 0)
            return E_FAIL;
        break;

    case DXGI_FORMAT_R32G32B32A32_FLOAT:
    case DXGI_FORMAT_R32G32B32_FLOAT:    break;

    default:                             return /* HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED) */ static_cast<HRESULT>(0x80070032L);
    }

#ifdef _WIN32
    std::string fileName;
    int const   nameLength = WideCharToMultiByte(CP_UTF8, 0, szFile, -1, nullptr, 0, nullptr, nullptr);
    if (nameLength > 0)
    {
        fileName.resize(static_cast<size_t>(nameLength));
        int const result = WideCharToMultiByte(CP_UTF8, 0, szFile, -1, fileName.data(), nameLength, nullptr, nullptr);
        if (result <= 0)
        {
            fileName.clear();
        }
    }

    // Create file and write header
    ScopedHandle hFile(safe_handle(CreateFile2(szFile, GENERIC_WRITE, 0, CREATE_ALWAYS, nullptr)));
    if (!hFile)
    {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    auto_delete_file delonfail(hFile.get());

    OutputFileStream stream(hFile.get(), fileName.c_str());
#else
    std::wstring wFileName(szFile);
    std::string  fileName(wFileName.cbegin(), wFileName.cend());
#endif

    HRESULT hr = S_OK;

    try
    {
        auto const width  = static_cast<int>(image.width);
        auto const height = static_cast<int>(image.height);

#ifdef _WIN32
        Imf::RgbaOutputFile file(stream, Imf::Header(width, height), Imf::WRITE_RGBA);
#else
        Imf::RgbaOutputFile file(fileName.c_str(), Imf::Header(width, height), Imf::WRITE_RGBA);
#endif

        if (image.format == DXGI_FORMAT_R16G16B16A16_FLOAT)
        {
            file.setFrameBuffer(reinterpret_cast<Imf::Rgba const*>(image.pixels), 1, image.rowPitch / 8);
            file.writePixels(height);
        }
        else
        {
            auto const bytes = static_cast<uint64_t>(image.width) * static_cast<uint64_t>(image.height);

            if (bytes > static_cast<uint64_t>(UINT32_MAX))
            {
                return /* HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW) */ static_cast<HRESULT>(0x80070216L);
            }

            std::unique_ptr<XMHALF4[]> temp(new (std::nothrow) XMHALF4[static_cast<size_t>(bytes)]);
            if (!temp)
                return E_OUTOFMEMORY;

            file.setFrameBuffer(reinterpret_cast<Imf::Rgba const*>(temp.get()), 1, image.width);

            auto sPtr = image.pixels;
            auto dPtr = temp.get();
            if (image.format == DXGI_FORMAT_R32G32B32A32_FLOAT)
            {
                for (int j = 0; j < height; ++j)
                {
                    auto srcPtr  = reinterpret_cast<const XMFLOAT4*>(sPtr);
                    auto destPtr = dPtr;
                    for (int k = 0; k < width; ++k, ++srcPtr, ++destPtr)
                    {
                        const XMVECTOR v = XMLoadFloat4(srcPtr);
                        PackedVector::XMStoreHalf4(destPtr, v);
                    }

                    sPtr += image.rowPitch;
                    dPtr += width;

                    file.writePixels(1);
                }
            }
            else
            {
                assert(image.format == DXGI_FORMAT_R32G32B32_FLOAT);

                for (int j = 0; j < height; ++j)
                {
                    auto srcPtr  = reinterpret_cast<const XMFLOAT3*>(sPtr);
                    auto destPtr = dPtr;
                    for (int k = 0; k < width; ++k, ++srcPtr, ++destPtr)
                    {
                        XMVECTOR v = XMLoadFloat3(srcPtr);
                        v          = XMVectorSelect(g_XMIdentityR3, v, g_XMSelect1110);
                        PackedVector::XMStoreHalf4(destPtr, v);
                    }

                    sPtr += image.rowPitch;
                    dPtr += width;

                    file.writePixels(1);
                }
            }
        }
    }
#ifdef _WIN32
    catch (com_exception const& exc)
    {
#ifdef _DEBUG
        OutputDebugStringA(exc.what());
#endif
        hr = exc.get_result();
    }
#endif
#if defined(_WIN32) && defined(_DEBUG)
    catch (std::exception const& exc)
    {
        OutputDebugStringA(exc.what());
        hr = E_FAIL;
    }
#else
    catch (std::exception const&)
    {
        hr = E_FAIL;
    }
#endif
    catch (...)
    {
        hr = E_UNEXPECTED;
    }

    if (FAILED(hr))
        return hr;

#ifdef _WIN32
    delonfail.clear();
#endif

    return S_OK;
}
