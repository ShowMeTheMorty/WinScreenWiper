#include "renderer.h"

#include <d3dcompiler.h>
#include <wincodec.h>

#include <array>
#include <cstdint>
#include <new>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

constexpr char builtInShader[] = R"(
Texture2D inputTexture : register(t0);
SamplerState inputSampler : register(s0);

struct Vertex {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

Vertex vertexMain(uint id : SV_VertexID) {
    Vertex vertex;
    vertex.uv = float2(id & 1, id >> 1);
    vertex.position = float4(vertex.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return vertex;
}

float4 pixelMain(Vertex vertex) : SV_Target {
    return inputTexture.Sample(inputSampler, vertex.uv);
}
)";

struct FrameConstants {
    float resolution[2];
    float time;
    float deltaTime;
    float textureResolution[2];
    float padding[2];
};
static_assert(sizeof(FrameConstants) == 32);

std::wstring compilerMessage(ID3DBlob& blob) {
    const auto* text = static_cast<const char*>(blob.GetBufferPointer());
    const int length = MultiByteToWideChar(CP_ACP, 0, text, -1, nullptr, 0);
    if (length <= 1) return {};
    std::wstring result(length, L'\0');
    MultiByteToWideChar(CP_ACP, 0, text, -1, result.data(), length);
    result.pop_back();
    return result;
}

HRESULT createTexture(ID3D11Device& device, UINT width, UINT height,
                      const void* pixels, ID3D11ShaderResourceView** view) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{pixels, width * 4, 0};

    ComPtr<ID3D11Texture2D> texture;
    const HRESULT result = device.CreateTexture2D(&desc, &data, texture.GetAddressOf());
    if (FAILED(result)) return result;
    return device.CreateShaderResourceView(texture.Get(), nullptr, view);
}

bool decodeImage(const std::filesystem::path& path, UINT& width, UINT& height,
                 std::vector<std::uint8_t>& pixels) {
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(factory.GetAddressOf())))) return false;

    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf()))) return false;

    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) return false;
    if (FAILED(frame->GetSize(&width, &height)) || !width || !height ||
        width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) return false;

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(converter.GetAddressOf()))) return false;
    if (FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA,
                WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return false;

    const UINT stride = width * 4;
    pixels.resize(static_cast<std::size_t>(stride) * height);
    return SUCCEEDED(converter->CopyPixels(nullptr, stride, static_cast<UINT>(pixels.size()),
                                          pixels.data()));
}

}  // namespace

HRESULT Renderer::initialize(HWND window, const std::filesystem::path& texturePath) {
    DXGI_SWAP_CHAIN_DESC swap{};
    swap.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swap.SampleDesc.Count = 1;
    swap.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swap.BufferCount = 2;
    swap.OutputWindow = window;
    swap.Windowed = TRUE;
    swap.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    constexpr D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_11_0;
    HRESULT result = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        0, &featureLevel, 1, D3D11_SDK_VERSION, &swap, swapChain_.GetAddressOf(),
        device_.GetAddressOf(), nullptr, context_.GetAddressOf());
    if (FAILED(result)) {
        result = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
            0, &featureLevel, 1, D3D11_SDK_VERSION, &swap, swapChain_.ReleaseAndGetAddressOf(),
            device_.ReleaseAndGetAddressOf(), nullptr, context_.ReleaseAndGetAddressOf());
        if (FAILED(result)) return result;
    }

    ComPtr<IDXGIFactory> factory;
    result = swapChain_->GetParent(IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(result)) return result;
    result = factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);
    if (FAILED(result)) return result;

    ComPtr<ID3DBlob> shader;
    result = D3DCompile(builtInShader, sizeof(builtInShader) - 1, "built-in", nullptr, nullptr,
                        "vertexMain", "vs_5_0", 0, 0, shader.GetAddressOf(), nullptr);
    if (FAILED(result)) return result;
    result = device_->CreateVertexShader(shader->GetBufferPointer(), shader->GetBufferSize(),
                                         nullptr, vertexShader_.GetAddressOf());
    if (FAILED(result)) return result;

    result = D3DCompile(builtInShader, sizeof(builtInShader) - 1, "built-in", nullptr, nullptr,
                        "pixelMain", "ps_5_0", 0, 0, shader.ReleaseAndGetAddressOf(), nullptr);
    if (FAILED(result)) return result;
    result = device_->CreatePixelShader(shader->GetBufferPointer(), shader->GetBufferSize(),
                                        nullptr, pixelShader_.GetAddressOf());
    if (FAILED(result)) return result;

    D3D11_BUFFER_DESC constants{};
    constants.ByteWidth = sizeof(FrameConstants);
    constants.Usage = D3D11_USAGE_DEFAULT;
    constants.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    result = device_->CreateBuffer(&constants, nullptr, constants_.GetAddressOf());
    if (FAILED(result)) return result;

    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.MaxAnisotropy = 1;
    sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    result = device_->CreateSamplerState(&sampler, sampler_.GetAddressOf());
    if (FAILED(result)) return result;

    loadTexture(texturePath);
    if (!texture_) return E_FAIL;
    return createTarget();
}

void Renderer::loadTexture(const std::filesystem::path& path) {
    if (!path.empty()) {
        std::vector<std::uint8_t> pixels;
        try {
            if (decodeImage(path, textureWidth_, textureHeight_, pixels) &&
                SUCCEEDED(createTexture(*device_.Get(), textureWidth_, textureHeight_,
                                        pixels.data(), texture_.GetAddressOf()))) return;
        } catch (const std::bad_alloc&) {
            // An image too large to load also uses the checkerboard.
        }
        OutputDebugStringW((L"WinScreenWiper could not load texture: " + path.wstring() + L"\n").c_str());
    }

    constexpr UINT size = 64;
    std::array<std::uint32_t, size * size> checker{};
    for (UINT y = 0; y < size; ++y) {
        for (UINT x = 0; x < size; ++x) {
            checker[y * size + x] = ((x / 8 + y / 8) % 2 == 0) ? 0xff313131 : 0xff898989;
        }
    }
    textureWidth_ = textureHeight_ = size;
    createTexture(*device_.Get(), size, size, checker.data(), texture_.ReleaseAndGetAddressOf());
}

bool Renderer::reloadShader(const std::filesystem::path& path, std::wstring& error) {
    ComPtr<ID3DBlob> shader;
    ComPtr<ID3DBlob> diagnostics;
    HRESULT result = D3DCompileFromFile(path.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
        "main", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, shader.GetAddressOf(),
        diagnostics.GetAddressOf());
    if (FAILED(result)) {
        error = diagnostics ? compilerMessage(*diagnostics.Get()) : L"Unable to compile " + path.wstring();
        return false;
    }

    ComPtr<ID3D11PixelShader> replacement;
    result = device_->CreatePixelShader(shader->GetBufferPointer(), shader->GetBufferSize(),
                                        nullptr, replacement.GetAddressOf());
    if (FAILED(result)) {
        error = L"Direct3D could not create the pixel shader from " + path.wstring();
        return false;
    }
    pixelShader_ = std::move(replacement);
    return true;
}

HRESULT Renderer::createTarget() {
    ComPtr<ID3D11Texture2D> buffer;
    HRESULT result = swapChain_->GetBuffer(0, IID_PPV_ARGS(buffer.GetAddressOf()));
    if (FAILED(result)) return result;
    D3D11_TEXTURE2D_DESC desc{};
    buffer->GetDesc(&desc);
    width_ = desc.Width;
    height_ = desc.Height;
    return device_->CreateRenderTargetView(buffer.Get(), nullptr, target_.GetAddressOf());
}

HRESULT Renderer::draw(UINT width, UINT height, float time, float deltaTime) {
    if (width != width_ || height != height_) {
        context_->OMSetRenderTargets(0, nullptr, nullptr);
        target_.Reset();
        HRESULT result = swapChain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
        if (FAILED(result)) return result;
        result = createTarget();
        if (FAILED(result)) return result;
    }

    if (occluded_) {
        const HRESULT result = swapChain_->Present(0, DXGI_PRESENT_TEST);
        if (result != S_OK) return result;
        occluded_ = false;
    }

    const FrameConstants frame{{static_cast<float>(width), static_cast<float>(height)},
        time, deltaTime, {static_cast<float>(textureWidth_), static_cast<float>(textureHeight_)}, {}};
    const D3D11_VIEWPORT viewport{0, 0, frame.resolution[0], frame.resolution[1], 0, 1};
    context_->UpdateSubresource(constants_.Get(), 0, nullptr, &frame, 0, 0);
    context_->RSSetViewports(1, &viewport);
    context_->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    context_->VSSetShader(vertexShader_.Get(), nullptr, 0);
    context_->PSSetShader(pixelShader_.Get(), nullptr, 0);
    context_->PSSetConstantBuffers(0, 1, constants_.GetAddressOf());
    context_->PSSetShaderResources(0, 1, texture_.GetAddressOf());
    context_->PSSetSamplers(0, 1, sampler_.GetAddressOf());
    context_->Draw(4, 0);

    const HRESULT result = swapChain_->Present(1, 0);
    occluded_ = result == DXGI_STATUS_OCCLUDED;
    return result;
}
