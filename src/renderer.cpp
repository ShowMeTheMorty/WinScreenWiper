#include "renderer.h"

#include <d3dcompiler.h>
#include <wincodec.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <new>
#include <utility>

using Microsoft::WRL::ComPtr;

namespace {

constexpr DXGI_FORMAT renderFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr UINT msaaSamples = 4;
constexpr UINT spriteSheetSize = 2048;

constexpr char builtInShader[] = R"(
Texture2D inputTexture : register(t0);
SamplerState inputSampler : register(s0);

cbuffer Frame : register(b0) {
    float2 resolution;
};

cbuffer Sprite : register(b1) {
    float2 spriteTopLeft;
    float spriteSize;
    uint tileIndex;
};

struct Vertex {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

struct SpriteVertex {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float2 screenUV : TEXCOORD1;
};

Vertex vertexMain(uint id : SV_VertexID) {
    Vertex vertex;
    vertex.uv = float2(id & 1, id >> 1);
    vertex.position = float4(vertex.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return vertex;
}

SpriteVertex spriteVertexMain(uint id : SV_VertexID) {
    SpriteVertex vertex;
    vertex.uv = float2(id & 1, id >> 1);
    vertex.screenUV = (spriteTopLeft + vertex.uv * spriteSize) / resolution;
    vertex.position = float4(vertex.screenUV * float2(2, -2) + float2(-1, 1), 0, 1);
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

struct SpriteConstants {
    float topLeft[2];
    float size;
    UINT tileIndex;
};
static_assert(sizeof(SpriteConstants) == 16);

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
                 std::vector<std::uint8_t>& pixels, UINT requiredSide) {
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
        height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        (requiredSide && (width != requiredSide || height != requiredSide))) return false;

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(converter.GetAddressOf()))) return false;
    if (FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA,
                WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return false;

    const UINT stride = width * 4;
    pixels.resize(static_cast<std::size_t>(stride) * height);
    return SUCCEEDED(converter->CopyPixels(nullptr, stride, static_cast<UINT>(pixels.size()),
                                          pixels.data()));
}

bool loadImageTexture(ID3D11Device& device, const std::filesystem::path& path,
                      UINT& width, UINT& height, ID3D11ShaderResourceView** view,
                      UINT requiredSide = 0) {
    if (path.empty()) return false;
    try {
        std::vector<std::uint8_t> pixels;
        if (decodeImage(path, width, height, pixels, requiredSide) &&
            SUCCEEDED(createTexture(device, width, height, pixels.data(), view))) return true;
    } catch (const std::bad_alloc&) {
        // The caller handles a texture that could not be loaded.
    }
    OutputDebugStringW((L"WinScreenWiper could not load texture: " + path.wstring() + L"\n").c_str());
    return false;
}

HRESULT createConstantBuffer(ID3D11Device& device, UINT size, ID3D11Buffer** buffer) {
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = size;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    return device.CreateBuffer(&desc, nullptr, buffer);
}

HRESULT createVertexShader(ID3D11Device& device, const char* entry, ID3D11VertexShader** vertex) {
    ComPtr<ID3DBlob> shader;
    const HRESULT result = D3DCompile(builtInShader, sizeof(builtInShader) - 1, "built-in",
        nullptr, nullptr, entry, "vs_5_0", 0, 0, shader.GetAddressOf(), nullptr);
    if (FAILED(result)) return result;
    return device.CreateVertexShader(shader->GetBufferPointer(), shader->GetBufferSize(),
                                     nullptr, vertex);
}

bool moveAndWrap(float& value, double displacement, float halfSize) {
    const double next = value + displacement;
    const double span = 1.0 + 2.0 * halfSize;
    const double offset = next + halfSize;
    if (offset >= 0.0 && offset < span) {
        value = static_cast<float>(next);
        return false;
    }
    const double wrapped = std::fmod(offset, span);
    value = static_cast<float>((wrapped < 0.0 ? wrapped + span : wrapped) - halfSize);
    return true;
}

}  // namespace

HRESULT Renderer::initialize(HWND window, const RendererSettings& settings) {
    DXGI_SWAP_CHAIN_DESC swap{};
    swap.BufferDesc.Format = renderFormat;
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

    result = createVertexShader(*device_.Get(), "vertexMain", vertexShader_.GetAddressOf());
    if (FAILED(result)) return result;

    ComPtr<ID3DBlob> shader;
    result = D3DCompile(builtInShader, sizeof(builtInShader) - 1, "built-in", nullptr, nullptr,
                        "pixelMain", "ps_5_0", 0, 0, shader.GetAddressOf(), nullptr);
    if (FAILED(result)) return result;
    result = device_->CreatePixelShader(shader->GetBufferPointer(), shader->GetBufferSize(),
                                        nullptr, pixelShader_.GetAddressOf());
    if (FAILED(result)) return result;

    result = createConstantBuffer(*device_.Get(), sizeof(FrameConstants), constants_.GetAddressOf());
    if (FAILED(result)) return result;

    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.MaxAnisotropy = 1;
    sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    result = device_->CreateSamplerState(&sampler, sampler_.GetAddressOf());
    if (FAILED(result)) return result;

    UINT qualityLevels = 0;
    supportsMsaa_ = SUCCEEDED(device_->CheckMultisampleQualityLevels(
        renderFormat, msaaSamples, &qualityLevels)) && qualityLevels > 0;
    if (supportsMsaa_) {
        D3D11_RASTERIZER_DESC rasterizer{};
        rasterizer.FillMode = D3D11_FILL_SOLID;
        rasterizer.CullMode = D3D11_CULL_BACK;
        rasterizer.DepthClipEnable = TRUE;
        rasterizer.MultisampleEnable = TRUE;
        result = device_->CreateRasterizerState(&rasterizer, rasterizer_.GetAddressOf());
        if (FAILED(result)) return result;
    }

    result = loadTextures(settings);
    if (FAILED(result)) return result;
    if (spriteSheet_) {
        result = createSpritePipeline(settings);
        if (FAILED(result)) return result;
    }
    return createTarget();
}

HRESULT Renderer::loadTextures(const RendererSettings& settings) {
    if (!loadImageTexture(*device_.Get(), settings.texturePath, textureWidth_, textureHeight_,
                          texture_.GetAddressOf())) {
        constexpr UINT size = 64;
        std::array<std::uint32_t, size * size> checker{};
        for (UINT y = 0; y < size; ++y) {
            for (UINT x = 0; x < size; ++x) {
                checker[y * size + x] = ((x / 8 + y / 8) % 2 == 0) ? 0xff313131 : 0xff898989;
            }
        }
        textureWidth_ = textureHeight_ = size;
        const HRESULT result = createTexture(*device_.Get(), size, size, checker.data(),
                                              texture_.ReleaseAndGetAddressOf());
        if (FAILED(result)) return result;
    }

    UINT width = 0, height = 0;
    if (!loadImageTexture(*device_.Get(), settings.sparklePath, width, height,
                          sparkleTexture_.GetAddressOf())) {
        constexpr std::uint32_t black = 0;
        const HRESULT result = createTexture(*device_.Get(), 1, 1, &black,
                                              sparkleTexture_.ReleaseAndGetAddressOf());
        if (FAILED(result)) return result;
    }
    if (settings.spriteTileCount && settings.spriteSpawnCount) {
        loadImageTexture(*device_.Get(), settings.spriteSheetPath, width, height,
                         spriteSheet_.GetAddressOf(), spriteSheetSize);
    }
    return S_OK;
}

HRESULT Renderer::createSpritePipeline(const RendererSettings& settings) {
    HRESULT result = createVertexShader(*device_.Get(), "spriteVertexMain",
                                         spriteVertexShader_.GetAddressOf());
    if (FAILED(result)) return result;
    result = createConstantBuffer(*device_.Get(), sizeof(SpriteConstants),
                                  spriteConstants_.GetAddressOf());
    if (FAILED(result)) return result;

    D3D11_BLEND_DESC blend{};
    auto& target = blend.RenderTarget[0];
    target.BlendEnable = TRUE;
    target.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    target.DestBlend = D3D11_BLEND_ONE;
    target.BlendOp = D3D11_BLEND_OP_ADD;
    target.SrcBlendAlpha = D3D11_BLEND_ONE;
    target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    result = device_->CreateBlendState(&blend, spriteBlend_.GetAddressOf());
    if (FAILED(result)) return result;

    spriteRandom_.seed(std::random_device{}());
    spriteTileCount_ = settings.spriteTileCount;
    std::uniform_real_distribution<float> position(0.0f, 1.0f);
    std::uniform_real_distribution<float> angle(0.35f, 1.22f);
    std::uniform_real_distribution<float> speed(0.06f, 0.165f);
    std::bernoulli_distribution positive;
    std::uniform_int_distribution<UINT> tile(0, spriteTileCount_ - 1);
    sprites_.reserve(settings.spriteSpawnCount);
    for (UINT i = 0; i < settings.spriteSpawnCount; ++i) {
        const float direction = angle(spriteRandom_);
        const float magnitude = speed(spriteRandom_) * settings.spriteSpeedMultiplier;
        const float vx = std::cos(direction) * magnitude * (positive(spriteRandom_) ? 1.0f : -1.0f);
        const float vy = std::sin(direction) * magnitude * (positive(spriteRandom_) ? 1.0f : -1.0f);
        sprites_.push_back({position(spriteRandom_), position(spriteRandom_), vx, vy, tile(spriteRandom_)});
    }
    return S_OK;
}

namespace {

class ShaderIncludes final : public ID3DInclude {
public:
    ShaderIncludes(const std::filesystem::path& shader, const std::filesystem::path& sparkle)
        : shaderDirectory_(shader.parent_path()), sparkle_(sparkle) {}

    HRESULT STDMETHODCALLTYPE Open(D3D_INCLUDE_TYPE, LPCSTR filename, LPCVOID parentData,
                                    LPCVOID* data, UINT* bytes) override try {
        const std::filesystem::path request(filename);
        ComPtr<ID3DBlob> contents;
        std::filesystem::path path;
        const auto read = [&](std::filesystem::path candidate) {
            path = std::move(candidate);
            return D3DReadFileToBlob(path.c_str(), contents.ReleaseAndGetAddressOf());
        };

        HRESULT result;
        if (_wcsicmp(request.lexically_normal().c_str(), L"sparkle.hlsli") == 0) {
            result = read(sparkle_);
            if (FAILED(result)) failedSparkle_ = true;
        } else {
            const auto parent = std::find_if(openFiles_.rbegin(), openFiles_.rend(),
                [&](const OpenFile& file) { return file.contents->GetBufferPointer() == parentData; });
            // The compiler may omit parentData for a nested include.
            const auto& directory = parent != openFiles_.rend() ? parent->directory :
                (openFiles_.empty() ? shaderDirectory_ : openFiles_.back().directory);
            result = read(directory / request);
            if (FAILED(result) && request.is_relative() && directory != shaderDirectory_) {
                result = read(shaderDirectory_ / request);
            }
            if (FAILED(result) && request.is_relative()) {
                result = read(std::filesystem::absolute(request));
            }
        }
        if (FAILED(result)) return result;
        const auto size = contents->GetBufferSize();
        if (size > UINT_MAX) return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);

        openFiles_.push_back({path.parent_path(), std::move(contents)});
        *data = openFiles_.back().contents->GetBufferPointer();
        *bytes = static_cast<UINT>(size);
        return S_OK;
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    } catch (const std::filesystem::filesystem_error&) {
        return E_FAIL;
    }

    HRESULT STDMETHODCALLTYPE Close(LPCVOID data) override {
        const auto file = std::find_if(openFiles_.begin(), openFiles_.end(),
            [&](const OpenFile& open) { return open.contents->GetBufferPointer() == data; });
        if (file == openFiles_.end()) return E_INVALIDARG;
        openFiles_.erase(file);
        return S_OK;
    }

    bool failedSparkle() const { return failedSparkle_; }

private:
    struct OpenFile {
        std::filesystem::path directory;
        ComPtr<ID3DBlob> contents;
    };

    std::filesystem::path shaderDirectory_;
    const std::filesystem::path& sparkle_;
    std::vector<OpenFile> openFiles_;
    bool failedSparkle_ = false;
};

std::wstring reloadPixelShader(ID3D11Device& device, const std::filesystem::path& path,
                               const std::filesystem::path& sparkleInclude,
                               ComPtr<ID3D11PixelShader>& activeShader) {
    ComPtr<ID3DBlob> shader;
    ComPtr<ID3DBlob> diagnostics;
    ShaderIncludes includes(path, sparkleInclude);
    HRESULT result = D3DCompileFromFile(path.c_str(), nullptr, &includes,
        "main", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, shader.GetAddressOf(),
        diagnostics.GetAddressOf());
    if (FAILED(result)) {
        auto message = diagnostics ? compilerMessage(*diagnostics.Get()) : L"Unable to compile " + path.wstring();
        if (includes.failedSparkle()) message += L"\nUnable to read sparkle include " + sparkleInclude.wstring();
        return message;
    }

    ComPtr<ID3D11PixelShader> replacement;
    result = device.CreatePixelShader(shader->GetBufferPointer(), shader->GetBufferSize(),
                                        nullptr, replacement.GetAddressOf());
    if (FAILED(result)) {
        return L"Direct3D could not create the pixel shader from " + path.wstring();
    }
    activeShader = std::move(replacement);
    return {};
}

}  // namespace

std::wstring Renderer::reloadShaders(const ShaderPaths& paths) {
    auto effectError = reloadPixelShader(*device_.Get(), paths.effect, paths.sparkleInclude, pixelShader_);
    auto spriteError = reloadPixelShader(*device_.Get(), paths.sprite, paths.sparkleInclude, spritePixelShader_);
    if (effectError.empty()) return spriteError;
    if (spriteError.empty()) return effectError;
    return effectError + L"\n\n" + spriteError;
}

HRESULT Renderer::createTarget() {
    HRESULT result = swapChain_->GetBuffer(0, IID_PPV_ARGS(backBuffer_.GetAddressOf()));
    if (FAILED(result)) return result;
    D3D11_TEXTURE2D_DESC desc{};
    backBuffer_->GetDesc(&desc);
    width_ = desc.Width;
    height_ = desc.Height;
    if (supportsMsaa_) {
        D3D11_TEXTURE2D_DESC multisample{};
        multisample.Width = width_;
        multisample.Height = height_;
        multisample.MipLevels = 1;
        multisample.ArraySize = 1;
        multisample.Format = renderFormat;
        multisample.SampleDesc.Count = msaaSamples;
        multisample.Usage = D3D11_USAGE_DEFAULT;
        multisample.BindFlags = D3D11_BIND_RENDER_TARGET;
        result = device_->CreateTexture2D(&multisample, nullptr, multisampleBuffer_.GetAddressOf());
        if (SUCCEEDED(result)) {
            result = device_->CreateRenderTargetView(multisampleBuffer_.Get(), nullptr,
                                                      target_.GetAddressOf());
            if (SUCCEEDED(result)) return S_OK;
        }
        multisampleBuffer_.Reset();
        target_.Reset();
    }
    return device_->CreateRenderTargetView(backBuffer_.Get(), nullptr, target_.GetAddressOf());
}

void Renderer::drawSprites(float width, float height, float deltaTime) {
    const float size = height * 0.10f;
    const float halfWidth = size * 0.5f / width;
    const float halfHeight = size * 0.5f / height;
    const float step = std::min(deltaTime, 0.1f);
    const float horizontalStep = step * height / width;

    context_->OMSetBlendState(spriteBlend_.Get(), nullptr, UINT_MAX);
    context_->VSSetShader(spriteVertexShader_.Get(), nullptr, 0);
    context_->PSSetShader(spritePixelShader_.Get(), nullptr, 0);
    context_->VSSetConstantBuffers(0, 1, constants_.GetAddressOf());
    context_->VSSetConstantBuffers(1, 1, spriteConstants_.GetAddressOf());
    context_->PSSetConstantBuffers(1, 1, spriteConstants_.GetAddressOf());
    ID3D11ShaderResourceView* views[] = {spriteSheet_.Get(), sparkleTexture_.Get(), texture_.Get()};
    context_->PSSetShaderResources(0, 3, views);
    context_->PSSetSamplers(2, 1, sampler_.GetAddressOf());

    for (auto& sprite : sprites_) {
        const bool wrappedX = moveAndWrap(sprite.x, static_cast<double>(sprite.velocityX) * horizontalStep,
                                          halfWidth);
        const bool wrappedY = moveAndWrap(sprite.y, static_cast<double>(sprite.velocityY) * step, halfHeight);
        if ((wrappedX || wrappedY) && spriteTileCount_ > 1) {
            std::uniform_int_distribution<UINT> otherTile(0, spriteTileCount_ - 2);
            const UINT candidate = otherTile(spriteRandom_);
            // Skip the current tile while giving all other populated tiles equal odds.
            sprite.tileIndex = candidate < sprite.tileIndex ? candidate : candidate + 1;
        }
        const SpriteConstants data{{sprite.x * width - size * 0.5f, sprite.y * height - size * 0.5f},
                                   size, sprite.tileIndex};
        context_->UpdateSubresource(spriteConstants_.Get(), 0, nullptr, &data, 0, 0);
        context_->Draw(4, 0);
    }
}

HRESULT Renderer::draw(UINT width, UINT height, float time, float deltaTime) {
    if (width != width_ || height != height_) {
        context_->OMSetRenderTargets(0, nullptr, nullptr);
        target_.Reset();
        multisampleBuffer_.Reset();
        backBuffer_.Reset();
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

    FrameConstants frame{{static_cast<float>(width), static_cast<float>(height)},
        time, deltaTime, {static_cast<float>(textureWidth_), static_cast<float>(textureHeight_)}, {}};
    const D3D11_VIEWPORT viewport{0, 0, frame.resolution[0], frame.resolution[1], 0, 1};
    context_->UpdateSubresource(constants_.Get(), 0, nullptr, &frame, 0, 0);
    context_->RSSetViewports(1, &viewport);
    context_->RSSetState(multisampleBuffer_ ? rasterizer_.Get() : nullptr);
    context_->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
    context_->OMSetBlendState(nullptr, nullptr, UINT_MAX);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    context_->VSSetShader(vertexShader_.Get(), nullptr, 0);
    context_->PSSetShader(pixelShader_.Get(), nullptr, 0);
    context_->PSSetConstantBuffers(0, 1, constants_.GetAddressOf());
    ID3D11Buffer* noBuffer = nullptr;
    context_->PSSetConstantBuffers(1, 1, &noBuffer);
    ID3D11ShaderResourceView* views[] = {texture_.Get(), sparkleTexture_.Get(), nullptr};
    context_->PSSetShaderResources(0, 3, views);
    ID3D11SamplerState* samplers[] = {sampler_.Get(), sampler_.Get(), nullptr};
    context_->PSSetSamplers(0, 3, samplers);
    context_->Draw(4, 0);

    if (!sprites_.empty() && spritePixelShader_) {
        frame.textureResolution[0] = frame.textureResolution[1] = static_cast<float>(spriteSheetSize);
        context_->UpdateSubresource(constants_.Get(), 0, nullptr, &frame, 0, 0);
        drawSprites(frame.resolution[0], frame.resolution[1], deltaTime);
    }

    if (multisampleBuffer_) {
        context_->OMSetRenderTargets(0, nullptr, nullptr);
        context_->ResolveSubresource(backBuffer_.Get(), 0, multisampleBuffer_.Get(), 0, renderFormat);
    }
    const HRESULT result = swapChain_->Present(1, 0);
    occluded_ = result == DXGI_STATUS_OCCLUDED;
    return result;
}
