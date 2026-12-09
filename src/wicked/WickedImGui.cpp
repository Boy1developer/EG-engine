#include "WickedImGui.hpp"

#include <imgui.h>

#include <cstdint>
#include <cstring>

namespace eg::wicked {
namespace {

using namespace wi::graphics;

Shader g_vs;
Shader g_ps;
Texture g_fontTexture;
Sampler g_sampler;
InputLayout g_inputLayout;
PipelineState g_pso;

// Compiles one of the two Dear ImGui shaders next to the executable with DXC, reusing the
// bytecode a previous run cached. wi::renderer::LoadShader() is not used on purpose: with
// embedded engine shaders it first reports "shader dump doesn't contain shader" for any shader
// that is not part of the engine build, which reads like a fatal error in the Output panel even
// though the runtime compile that follows succeeds.
bool CompileImGuiShader(ShaderStage stage, const char* sourceFile, const char* binaryFile, Shader& shader) {
    GraphicsDevice* device = GetDevice();
    const std::string directory = wi::helper::GetCurrentPath() + "/";
    const std::string binaryPath = directory + binaryFile;

    if (wi::helper::FileExists(binaryPath) && !wi::shadercompiler::IsShaderOutdated(binaryPath)) {
        wi::vector<uint8_t> bytecode;
        if (wi::helper::FileRead(binaryPath, bytecode) && !bytecode.empty() &&
            device->CreateShader(stage, bytecode.data(), bytecode.size(), &shader, "main")) {
            return true;
        }
    }

    wi::shadercompiler::CompilerInput input;
    input.format = device->GetShaderFormat();
    input.stage = stage;
    input.entrypoint = "main";
    input.shadersourcefilename = directory + sourceFile;
    input.include_directories.push_back(directory);

    wi::shadercompiler::CompilerOutput output;
    wi::shadercompiler::Compile(input, output);

    if (!output.IsValid()) {
        wi::backlog::post("[EG] Dear ImGui shader failed to compile: " + input.shadersourcefilename + "\n" +
                              output.error_message,
                          wi::backlog::LogLevel::Error);
        return false;
    }
    if (!output.error_message.empty())
        wi::backlog::post(output.error_message, wi::backlog::LogLevel::Warning);

    wi::shadercompiler::SaveShaderAndMetadata(binaryPath, output);

    if (!device->CreateShader(stage, output.shaderdata, output.shadersize, &shader, "main")) {
        wi::backlog::post("[EG] Could not create a Shader object for " + binaryPath,
                          wi::backlog::LogLevel::Error);
        return false;
    }
    return true;
}

bool CreateDeviceObjects() {
    ImGuiIO& io = ImGui::GetIO();

    unsigned char* pixels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    TextureDesc textureDesc;
    textureDesc.width = static_cast<uint32_t>(width);
    textureDesc.height = static_cast<uint32_t>(height);
    textureDesc.mip_levels = 1;
    textureDesc.array_size = 1;
    textureDesc.format = Format::R8G8B8A8_UNORM;
    textureDesc.bind_flags = BindFlag::SHADER_RESOURCE;

    SubresourceData textureData;
    textureData.data_ptr = pixels;
    textureData.row_pitch = width * GetFormatStride(textureDesc.format);
    textureData.slice_pitch = textureData.row_pitch * height;

    GraphicsDevice* device = wi::graphics::GetDevice();
    device->CreateTexture(&textureDesc, &textureData, &g_fontTexture);

    SamplerDesc samplerDesc;
    samplerDesc.address_u = TextureAddressMode::WRAP;
    samplerDesc.address_v = TextureAddressMode::WRAP;
    samplerDesc.address_w = TextureAddressMode::WRAP;
    samplerDesc.filter = Filter::MIN_MAG_MIP_LINEAR;
    device->CreateSampler(&samplerDesc, &g_sampler);

    io.Fonts->SetTexID((ImTextureID)(uintptr_t)&g_fontTexture);

    g_inputLayout.elements = {
        {"POSITION", 0, Format::R32G32_FLOAT, 0, (uint32_t)IM_OFFSETOF(ImDrawVert, pos),
         InputClassification::PER_VERTEX_DATA},
        {"TEXCOORD", 0, Format::R32G32_FLOAT, 0, (uint32_t)IM_OFFSETOF(ImDrawVert, uv),
         InputClassification::PER_VERTEX_DATA},
        {"COLOR", 0, Format::R8G8B8A8_UNORM, 0, (uint32_t)IM_OFFSETOF(ImDrawVert, col),
         InputClassification::PER_VERTEX_DATA},
    };

    PipelineStateDesc desc;
    desc.vs = &g_vs;
    desc.ps = &g_ps;
    desc.il = &g_inputLayout;
    desc.dss = wi::renderer::GetDepthStencilState(wi::enums::DSSTYPE_DEPTHREAD);
    desc.rs = wi::renderer::GetRasterizerState(wi::enums::RSTYPE_DOUBLESIDED);
    desc.bs = wi::renderer::GetBlendState(wi::enums::BSTYPE_TRANSPARENT);
    desc.pt = PrimitiveTopology::TRIANGLELIST;
    if (!device->CreatePipelineState(&desc, &g_pso)) {
        wi::backlog::post("[EG] Could not create the Dear ImGui pipeline state.", wi::backlog::LogLevel::Error);
        return false;
    }
    return true;
}

}  // namespace

bool ImGuiRendererInit() {
    // ImGuiVS.hlsl / ImGuiPS.hlsl sit next to the executable (copied by CMake); the working
    // directory is set to the executable folder in WinMain.
    const bool shaders_ready = CompileImGuiShader(ShaderStage::VS, "ImGuiVS.hlsl", "ImGuiVS.cso", g_vs) &&
                               CompileImGuiShader(ShaderStage::PS, "ImGuiPS.hlsl", "ImGuiPS.cso", g_ps);

    ImGuiIO& io = ImGui::GetIO();
    io.BackendRendererName = "eg_wicked";
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;

    if (!shaders_ready) {
        wi::backlog::post("[EG] The editor UI cannot be drawn without its shaders. Make sure ImGuiVS.hlsl, "
                          "ImGuiPS.hlsl and dxcompiler.dll are next to EGEngine.exe.",
                          wi::backlog::LogLevel::Error);
    }
    return CreateDeviceObjects();
}

void ImGuiRendererShutdown() {
    g_fontTexture = Texture();
    g_sampler = Sampler();
    g_pso = PipelineState();
    g_vs = Shader();
    g_ps = Shader();
}

void ImGuiRendererRender(CommandList cmd) {
    ImDrawData* drawData = ImGui::GetDrawData();
    if (!drawData || drawData->TotalVtxCount == 0)
        return;

    const int fbWidth = static_cast<int>(drawData->DisplaySize.x * drawData->FramebufferScale.x);
    const int fbHeight = static_cast<int>(drawData->DisplaySize.y * drawData->FramebufferScale.y);
    if (fbWidth <= 0 || fbHeight <= 0)
        return;

    GraphicsDevice* device = wi::graphics::GetDevice();

    const uint64_t vbSize = sizeof(ImDrawVert) * static_cast<uint64_t>(drawData->TotalVtxCount);
    const uint64_t ibSize = sizeof(ImDrawIdx) * static_cast<uint64_t>(drawData->TotalIdxCount);
    auto vertexAllocation = device->AllocateGPU(vbSize, cmd);
    auto indexAllocation = device->AllocateGPU(ibSize, cmd);

    auto* vertexMemory = reinterpret_cast<ImDrawVert*>(vertexAllocation.data);
    auto* indexMemory = reinterpret_cast<ImDrawIdx*>(indexAllocation.data);
    for (int i = 0; i < drawData->CmdListsCount; ++i) {
        const ImDrawList* list = drawData->CmdLists[i];
        std::memcpy(vertexMemory, list->VtxBuffer.Data, list->VtxBuffer.Size * sizeof(ImDrawVert));
        std::memcpy(indexMemory, list->IdxBuffer.Data, list->IdxBuffer.Size * sizeof(ImDrawIdx));
        vertexMemory += list->VtxBuffer.Size;
        indexMemory += list->IdxBuffer.Size;
    }

    struct Constants {
        float mvp[4][4];
    } constants;
    {
        const float L = drawData->DisplayPos.x;
        const float R = drawData->DisplayPos.x + drawData->DisplaySize.x;
        const float T = drawData->DisplayPos.y;
        const float B = drawData->DisplayPos.y + drawData->DisplaySize.y;
        const float mvp[4][4] = {
            {2.0F / (R - L), 0.0F, 0.0F, 0.0F},
            {0.0F, 2.0F / (T - B), 0.0F, 0.0F},
            {0.0F, 0.0F, 0.5F, 0.0F},
            {(R + L) / (L - R), (T + B) / (B - T), 0.5F, 1.0F},
        };
        std::memcpy(constants.mvp, mvp, sizeof(mvp));
        device->BindDynamicConstantBuffer(constants, 0, cmd);
    }

    const GPUBuffer* vertexBuffers[] = {&vertexAllocation.buffer};
    const uint32_t strides[] = {sizeof(ImDrawVert)};
    const uint64_t offsets[] = {vertexAllocation.offset};
    device->BindVertexBuffers(vertexBuffers, 0, 1, strides, offsets, cmd);
    device->BindIndexBuffer(&indexAllocation.buffer, IndexBufferFormat::UINT16, indexAllocation.offset, cmd);

    Viewport viewport;
    viewport.width = static_cast<float>(fbWidth);
    viewport.height = static_cast<float>(fbHeight);
    device->BindViewports(1, &viewport, cmd);
    device->BindPipelineState(&g_pso, cmd);
    device->BindSampler(&g_sampler, 0, cmd);

    const ImVec2 clipOff = drawData->DisplayPos;
    int32_t vertexOffset = 0;
    uint32_t indexOffset = 0;
    for (int listIndex = 0; listIndex < drawData->CmdListsCount; ++listIndex) {
        const ImDrawList* list = drawData->CmdLists[listIndex];
        for (int cmdIndex = 0; cmdIndex < list->CmdBuffer.Size; ++cmdIndex) {
            const ImDrawCmd* drawCmd = &list->CmdBuffer[cmdIndex];
            if (drawCmd->UserCallback) {
                if (drawCmd->UserCallback != ImDrawCallback_ResetRenderState)
                    drawCmd->UserCallback(list, drawCmd);
            } else {
                const ImVec2 clipMin(drawCmd->ClipRect.x - clipOff.x, drawCmd->ClipRect.y - clipOff.y);
                const ImVec2 clipMax(drawCmd->ClipRect.z - clipOff.x, drawCmd->ClipRect.w - clipOff.y);
                if (clipMax.x > clipMin.x && clipMax.y > clipMin.y) {
                    Rect scissor;
                    scissor.left = static_cast<int32_t>(clipMin.x);
                    scissor.top = static_cast<int32_t>(clipMin.y);
                    scissor.right = static_cast<int32_t>(clipMax.x);
                    scissor.bottom = static_cast<int32_t>(clipMax.y);
                    device->BindScissorRects(1, &scissor, cmd);

                    const auto* texture = reinterpret_cast<const Texture*>(static_cast<uintptr_t>(drawCmd->GetTexID()));
                    device->BindResource(texture, 0, cmd);
                    device->DrawIndexed(drawCmd->ElemCount, indexOffset,
                                        vertexOffset, cmd);
                }
            }
            indexOffset += drawCmd->ElemCount;
        }
        vertexOffset += list->VtxBuffer.Size;
    }

    Rect scissor;
    scissor.left = 0;
    scissor.top = 0;
    scissor.right = fbWidth;
    scissor.bottom = fbHeight;
    device->BindScissorRects(1, &scissor, cmd);
}

}  // namespace eg::wicked
