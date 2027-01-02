#include "RoomView.hpp"
#include "geometry.hpp"
#include "animation.hpp"
#include "materials.hpp"
#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>
#include <vector>

namespace k1 {
namespace {
using namespace DirectX;
using Microsoft::WRL::ComPtr;

void check(HRESULT result, const char* what) {
    if (FAILED(result)) throw std::runtime_error(what);
}

std::vector<char> shader(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = input.tellg();
    if (size < 32 || size > 1024 * 1024) throw std::runtime_error("Missing or invalid room shader");
    std::vector<char> bytes(static_cast<size_t>(size));
    input.seekg(0, std::ios::beg);
    if (!input.read(bytes.data(), size)) throw std::runtime_error("Room shader read failed");
    return bytes;
}

ComPtr<ID3D11Buffer> buffer(ID3D11Device* device, UINT bind, UINT size, const void* bytes) {
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = size;
    desc.BindFlags = bind;
    desc.Usage = bytes ? D3D11_USAGE_IMMUTABLE : D3D11_USAGE_DEFAULT;
    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem = bytes;
    ComPtr<ID3D11Buffer> result;
    check(device->CreateBuffer(&desc, bytes ? &data : nullptr, result.GetAddressOf()), "Cannot allocate a room buffer");
    return result;
}

// Matches RoomFrame.hlsli. The last three vectors reconstruct position from
// positive view depth in the lighting pass without a per-pixel matrix inverse.
struct Frame {
    XMFLOAT4X4 viewProjection;
    XMFLOAT4 eye, forward, right, up;
    XMFLOAT4 fogData{0,0,0,0},atmosphere{1,1,1,0};
    XMFLOAT4 filterTint{1,1,1,-1},display{0,0,0,0};
    XMFLOAT4 shadowArea{0,0,0,0},shadowSource{0,0,0,0};
    materials::Illumination weaponLights{};
};
static_assert(sizeof(Frame) == 288);
static_assert(sizeof(Position) == 3 * sizeof(float));
static_assert(sizeof(Surface) == 7 * sizeof(float));
static_assert(sizeof(Influence)==24 && offsetof(Influence,weights)==8);
static_assert(sizeof(Bone)==3*sizeof(XMFLOAT4));
struct Material {
    XMFLOAT4 translation{0,0,0,0}, rotation{1,0,0,0}, tint{1,1,1,-1}, features{0,0,0,0};
    XMFLOAT4 tilt{1,0,1,0};
    XMFLOAT4 surfaceMode{1,0,0,0};
    materials::Illumination lights{};
    XMFLOAT4 bump{-1,0,1,0},offsetUV{0,0,0,0};
    XMFLOAT4 emission{0,0,0,0};
    XMFLOAT4 field{0,0,0,-1},fieldUV{1,1,0,0};
};
static_assert(sizeof(Material)==240 && sizeof(materials::Vertex)==64);
// A model can have dozens of sections. Compute its angles once, then use
// the exact same basis for CPU culling, the shadow pass and the color pass.
struct Placement {
    XMFLOAT4 translation{},tilt{};
    float cosine=1;

    void update(const Instance& pose) {
        translation={pose.origin.x,pose.origin.y,pose.origin.z+pose.lift,std::sin(pose.yaw)};
        cosine=std::cos(pose.yaw);
        tilt={std::cos(pose.pitch),std::sin(pose.pitch),std::cos(pose.roll),std::sin(pose.roll)};
    }
    void apply(Material& data) const {
        data.translation=translation;
        data.rotation.x=cosine;
        data.tilt=tilt;
    }
    Position world(Position p) const {
        if(tilt.y!=0 || tilt.w!=0 || tilt.x!=1.f || tilt.z!=1.f) {
            const float h=p.z*tilt.z+p.x*tilt.w;
            p={p.x*tilt.z-p.z*tilt.w,p.y*tilt.x-h*tilt.y,p.y*tilt.y+h*tilt.x};
        }
        return {translation.x+cosine*p.x+translation.w*p.y,
                translation.y+cosine*p.y-translation.w*p.x,translation.z+p.z};
    }
};
struct Draw {
    UINT start=0, count=0, frames=1, fps=0;
    UINT areaRoom=0;
    int object=-1;
    Material data;
    Blend blend=Blend::Opaque;
    bool decal=false,rigid=false;
    std::array<ID3D11ShaderResourceView*,3> inputs{};
    ID3D11ShaderResourceView* normal=nullptr;
    UINT bumpFrames=1,bumpFps=0;
    float scrollU=0,scrollV=0,jitter=0,jitterSpeed=0;
    Position center{};
    float radius=0;
    RoomJoint joint{};
    materials::SkinBounds skin;

    void textureFrame(Material& material,double elapsed) const {
        if(frames>1) material.rotation.y=float(std::uint64_t(elapsed*fps)%frames);
        if(bumpFrames>1) material.bump.y=float(std::uint64_t(elapsed*bumpFps)%bumpFrames);
        if(scrollU!=0 || scrollV!=0 || jitter!=0) {
            const float time=static_cast<float>(elapsed);
            const float phase=time*jitterSpeed*6.2831853f;
            material.offsetUV.x=scrollU*time+jitter*std::sin(phase);
            material.offsetUV.y=scrollV*time+jitter*std::sin(phase*1.34f);
        }
    }
};

ComPtr<ID3D11ShaderResourceView> upload(ID3D11Device* device,const Texture& image) {
    if (!image.width || image.width>4096 || !image.height || image.height>4096 ||
        !image.levels || image.levels>13 || !image.slices || image.slices>256 ||
        (image.cube && (image.slices!=6 || image.width!=image.height)))
        throw std::runtime_error("Invalid texture dimensions for D3D11");
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=image.width; desc.Height=image.height;
    desc.MipLevels=image.levels; desc.ArraySize=image.slices;
    desc.Format=image.format==PixelFormat::BC1 ? DXGI_FORMAT_BC1_UNORM :
                image.format==PixelFormat::BC3 ? DXGI_FORMAT_BC3_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count=1;
    desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    desc.Usage=D3D11_USAGE_IMMUTABLE;
    if (image.cube) desc.MiscFlags=D3D11_RESOURCE_MISC_TEXTURECUBE;
    std::vector<D3D11_SUBRESOURCE_DATA> sources;
    sources.reserve(image.slices*image.levels);
    std::size_t offset=0;
    for(UINT slice=0;slice<image.slices;++slice) {
        UINT w=image.width,h=image.height;
        for(UINT level=0;level<image.levels;++level) {
            const UINT pitch=image.pitch(w), bytes=pitch*image.rows(h);
            if (bytes>image.pixels.size()-offset) throw std::runtime_error("Texture mip data truncated");
            sources.push_back({image.pixels.data()+offset,pitch,bytes});
            offset+=bytes;
            w=std::max(w/2,1u); h=std::max(h/2,1u);
        }
    }
    if(offset!=image.pixels.size()) throw std::runtime_error("Unexpected texture mip data");
    // Preserve every supplied PC mip level. Opaque RGBA replacements (in
    // particular single-level TGA images) would otherwise shimmer on floors
    // and distant surfaces. Leave masks, decals, atlases and BC data alone.
    const bool generate=image.levels==1 && image.slices==1 && image.blend==Blend::Opaque &&
        image.format==PixelFormat::RGBA && !image.decal && std::min(image.width,image.height)>=8;
    if(generate) {
        desc.MipLevels=0;
        desc.BindFlags|=D3D11_BIND_RENDER_TARGET;
        desc.MiscFlags|=D3D11_RESOURCE_MISC_GENERATE_MIPS;
        desc.Usage=D3D11_USAGE_DEFAULT;
    }
    ComPtr<ID3D11Texture2D> texture;
    check(device->CreateTexture2D(&desc,generate?nullptr:sources.data(),texture.GetAddressOf()),"Cannot create PC texture");
    D3D11_SHADER_RESOURCE_VIEW_DESC view{};
    view.Format=desc.Format;
    if(image.cube) {
        view.ViewDimension=D3D11_SRV_DIMENSION_TEXTURECUBE;
        view.TextureCube.MipLevels=image.levels;
    } else {
        view.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        view.Texture2DArray.MipLevels=generate ? UINT(-1) : image.levels;
        view.Texture2DArray.ArraySize=image.slices;
    }
    ComPtr<ID3D11ShaderResourceView> input;
    check(device->CreateShaderResourceView(texture.Get(),&view,input.GetAddressOf()),"Cannot bind PC texture");
    if(generate) {
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(context.GetAddressOf());
        context->UpdateSubresource(texture.Get(),0,nullptr,sources.front().pSysMem,sources.front().SysMemPitch,0);
        context->GenerateMips(input.Get());
    }
    return input;
}

ComPtr<ID3D11BlendState> blending(ID3D11Device* device,bool add) {
    D3D11_BLEND_DESC desc{};
    auto& slot=desc.RenderTarget[0];
    slot.BlendEnable=TRUE;
    slot.SrcBlend=D3D11_BLEND_SRC_ALPHA;
    slot.DestBlend=add ? D3D11_BLEND_ONE : D3D11_BLEND_INV_SRC_ALPHA;
    slot.BlendOp=slot.BlendOpAlpha=D3D11_BLEND_OP_ADD;
    slot.SrcBlendAlpha=D3D11_BLEND_ONE;
    slot.DestBlendAlpha=D3D11_BLEND_ZERO;
    slot.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    ComPtr<ID3D11BlendState> state;
    check(device->CreateBlendState(&desc,state.GetAddressOf()),"Cannot create material blend state");
    return state;
}

ComPtr<ID3D11SamplerState> sampler(ID3D11Device* device,bool clamp) {
    D3D11_SAMPLER_DESC s{};
    s.Filter=clamp ? D3D11_FILTER_MIN_MAG_MIP_LINEAR : D3D11_FILTER_ANISOTROPIC;
    s.AddressU=s.AddressV=s.AddressW=clamp ? D3D11_TEXTURE_ADDRESS_CLAMP : D3D11_TEXTURE_ADDRESS_WRAP;
    s.MaxAnisotropy=8;
    s.ComparisonFunc=D3D11_COMPARISON_NEVER;
    s.MaxLOD=D3D11_FLOAT32_MAX;
    ComPtr<ID3D11SamplerState> state;
    check(device->CreateSamplerState(&s,state.GetAddressOf()),"Cannot create material sampler");
    return state;
}

Frame makeFrame(const RoomCamera& camera, UINT width, UINT height) {
    const float yaw = camera.yaw;
    const float pitch = std::clamp(camera.pitch, -XM_PIDIV2, XM_PIDIV2);
    const float aspect = float(width) / float(height);
    const float fov = XMConvertToRadians(std::clamp(camera.fov,1.f,160.f));
    const float slope = std::tan(fov * .5f);
    const auto eye = XMVectorSet(camera.x, camera.y, camera.z, 1);
    const auto forward = XMVectorSet(std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch), 0);
    const auto basis = XMVectorSet(std::cos(yaw), -std::sin(yaw), 0, 0);
    const auto right = XMVectorAdd(XMVectorScale(basis,std::cos(camera.roll)),
        XMVectorScale(XMVector3Cross(basis,forward),std::sin(camera.roll)));
    const auto up = XMVector3Cross(right, forward);
    // In the Z-up room a viewer facing +Y sees +X on screen right.
    const auto view = XMMatrixLookToRH(eye, forward, up);
    const float nearPlane=std::clamp(camera.near_clip,.001f,1000.f);
    const float farPlane=std::clamp(camera.far_clip,nearPlane+.1f,1000000.f);
    const auto projection = XMMatrixPerspectiveFovRH(fov, aspect, nearPlane, farPlane);
    Frame result{};
    const auto offset=XMMatrixTranslation(camera.offsetX,0,0);
    XMStoreFloat4x4(&result.viewProjection,XMMatrixMultiply(XMMatrixMultiply(view,projection),offset));
    result.display.z=camera.offsetX;
    // Several authored cameras are inside the roof or wall trim. Expose
    // the room through the back of the shell without clipping nearby actors.
    result.display.w=camera.inset ? 1.25f : 0.f;
    XMStoreFloat4(&result.eye, eye);
    XMStoreFloat4(&result.forward, forward);
    result.eye.w=nearPlane;
    result.forward.w=farPlane;
    XMStoreFloat4(&result.right, XMVectorScale(right, slope * aspect));
    XMStoreFloat4(&result.up, XMVectorScale(up, slope));
    result.right.w = 1.f / width;
    result.up.w = 1.f / height;
    return result;
}
} // namespace

struct RoomView::Impl {
    ComPtr<ID3D11Device> device;
    D3D11_RECT crop{};
    ComPtr<ID3D11Texture2D> pausedFrame;
    bool triedPause=false;
    // Only the 3D image is frozen. Direct2D still draws each menu and
    // notification at the selected DPI after this copy. No CPU readback.
    void capture(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target) {
        if(triedPause)return;
        triedPause=true;
        ComPtr<ID3D11Resource> source;
        target->GetResource(&source);
        ComPtr<ID3D11Texture2D> texture;
        if(FAILED(source.As(&texture)))return;
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        desc.BindFlags=desc.CPUAccessFlags=desc.MiscFlags=0;
        desc.Usage=D3D11_USAGE_DEFAULT;
        // A low-memory device can simply keep drawing live frames.
        if(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&pausedFrame)))
            ctx->CopyResource(pausedFrame.Get(),source.Get());
    }
    ComPtr<ID3D11Buffer> positions, surfaces, indices, frame, material;
    ComPtr<ID3D11Buffer> influences,palette;
    ComPtr<ID3D11ShaderResourceView> paletteInput;
    std::vector<Geometry::Rig> rigs;
    std::vector<MotionState> playback;
    struct AnimatedRoom {
        std::shared_ptr<RoomMotion> source;
        UINT offset=0;
        RoomCursor cursor{};
    };
    std::vector<AnimatedRoom> rooms;
    std::vector<Bone> rows;
    std::vector<UINT> offsets;
    ComPtr<ID3D11VertexShader> meshVS, lightVS;
    ComPtr<ID3D11PixelShader> meshPS, lightPS;
    ComPtr<ID3D11InputLayout> layout,spriteLayout;
    ComPtr<ID3D11RasterizerState> twoSided, decal;
    ComPtr<ID3D11DepthStencilState> transparentDepth;
    ComPtr<ID3D11SamplerState> repeat, clamp;
    ComPtr<ID3D11BlendState> alpha, additive;
    std::map<std::string,ComPtr<ID3D11ShaderResourceView>> textures;
    std::map<std::string,std::pair<UINT,UINT>> cycles;
    std::vector<Draw> batches;
    std::vector<std::size_t> firstBatch;
    std::vector<Instance> instances;
    AreaEnvironment environment;
    std::shared_ptr<const Visibility> visibility;
    std::vector<unsigned char> visibleActors;
    std::vector<Placement> placement;
    std::vector<PointLight> areaLights,restLights;
    std::vector<materials::Illumination> actorLights;
    std::vector<Emitter> emitters,restEmitters;
    std::shared_ptr<const Grass> grass;
    materials::Particles particles;
    materials::WeaponEffects weapons;
    ComPtr<ID3D11Buffer> sprites;
    std::vector<std::pair<float,std::size_t>> transparent;
    std::chrono::steady_clock::time_point began=std::chrono::steady_clock::now();
    ComPtr<ID3D11RenderTargetView> surface;
    ComPtr<ID3D11ShaderResourceView> surfaceInput;
    DXGI_FORMAT surfaceKind=DXGI_FORMAT_UNKNOWN;
    ComPtr<ID3D11DepthStencilView> depth;
    ComPtr<ID3D11DepthStencilView> shadowDepth;
    ComPtr<ID3D11ShaderResourceView> shadowInput;
    ComPtr<ID3D11SamplerState> shadowSampler;
    UINT count = 0, width = 0, height = 0;
    std::weak_ptr<SceneCache> identity;
    UINT roomVertices=0,roomIndices=0,vertexCapacity=0,indexCapacity=0;

    void loadRigs(const Geometry& mesh,UINT first,std::vector<Influence>& weights) {
        if(!mesh.rigs.empty() && mesh.rigs.size()!=mesh.instances.size())
            throw std::runtime_error("Actor rig count does not match models");
        rigs=mesh.rigs;
        playback.resize(rigs.size());
        offsets.resize(mesh.instances.size());
        weights.resize(mesh.vertices.size()-first);
        for(std::size_t i=0;i<rigs.size();++i) {
            const auto& rig=rigs[i];
            if(!rig.motion) continue;
            const auto& data=rig.motion->influences();
            const auto n=rig.motion->count();
            if(!n || n>65536 || rows.size()+n>262144 || rig.first<first || rig.first>mesh.vertices.size() ||
               data.size()>mesh.vertices.size()-rig.first) throw std::runtime_error("Invalid model palette");
            for(const auto& w:data) for(auto joint:w.nodes)
                if(joint>=n) throw std::runtime_error("Unknown model joint");
            std::copy(data.begin(),data.end(),weights.begin()+(rig.first-first));
            offsets[i]=static_cast<UINT>(rows.size()+1);
            rows.resize(rows.size()+n);
        }
        for(const auto& room:mesh.roomMotions) {
            const auto n=room && room->motion ? room->motion->count() : 0;
            if(!n || n>65536 || rows.size()+n>262144)
                throw std::runtime_error("Invalid room motion");
            rooms.push_back({room,static_cast<UINT>(rows.size())});
            rows.resize(rows.size()+n);
        }
        if(rows.empty()) rows.resize(1);
        palette=buffer(device.Get(),D3D11_BIND_SHADER_RESOURCE,static_cast<UINT>(rows.size()*sizeof(Bone)),nullptr);
        D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
        desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        desc.ViewDimension=D3D11_SRV_DIMENSION_BUFFER;
        desc.Buffer.NumElements=static_cast<UINT>(3*rows.size());
        check(device->CreateShaderResourceView(palette.Get(),&desc,paletteInput.GetAddressOf()),
              "Cannot create animated palette");
    }

    void streams(const Geometry& mesh,const Impl* previous) {
        // Original room meshes are the immutable prefix. A weapon change
        // updates the actor suffix, including indices and skin weights.
        const auto n=static_cast<UINT>(mesh.vertices.size());
        count=static_cast<UINT>(mesh.indices.size());
        roomVertices=mesh.rigs.empty()?n:mesh.rigs.front().first;
        if(roomVertices>n) throw std::runtime_error("Invalid scene split");
        roomIndices=count;
        for(const auto& section:mesh.sections) if(section.object>=0) {
            roomIndices=section.start;
            break;
        }
        const bool partial=previous && previous->roomVertices==roomVertices &&
            previous->roomIndices==roomIndices && previous->vertexCapacity>=n && previous->indexCapacity>=count;
        if(partial) {
            vertexCapacity=previous->vertexCapacity;indexCapacity=previous->indexCapacity;
            positions=previous->positions;surfaces=previous->surfaces;
            influences=previous->influences;indices=previous->indices;
        } else {
            vertexCapacity=n+std::min(8192u,UINT32_MAX/static_cast<UINT>(sizeof(Surface))-n);
            indexCapacity=count+std::min(32768u,UINT32_MAX/static_cast<UINT>(sizeof(UINT))-count);
            positions=buffer(device.Get(),D3D11_BIND_VERTEX_BUFFER,vertexCapacity*UINT(sizeof(Position)),nullptr);
            surfaces=buffer(device.Get(),D3D11_BIND_VERTEX_BUFFER,vertexCapacity*UINT(sizeof(Surface)),nullptr);
            influences=buffer(device.Get(),D3D11_BIND_VERTEX_BUFFER,vertexCapacity*UINT(sizeof(Influence)),nullptr);
            indices=buffer(device.Get(),D3D11_BIND_INDEX_BUFFER,indexCapacity*UINT(sizeof(UINT)),nullptr);
        }
        const UINT first=partial?roomVertices:0,start=partial?roomIndices:0;
        std::vector<Influence> weights;
        loadRigs(mesh,first,weights);
        if(previous) {
            began=previous->began;
            for(std::size_t i=0;i<rooms.size() && i<previous->rooms.size();++i)
                if(rooms[i].source==previous->rooms[i].source) rooms[i].cursor=previous->rooms[i].cursor;
            for(std::size_t i=0;i<rigs.size() && i<previous->rigs.size();++i)
                if(rigs[i].motion==previous->rigs[i].motion) playback[i]=previous->playback[i];
        }
        std::vector<Surface> defaults;
        if(mesh.surfaces.empty()) defaults.resize(n-first);
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(context.GetAddressOf());
        auto write=[&](ID3D11Buffer* stream,UINT from,UINT to,UINT stride,const void* data) {
            if(from>=to) return;
            const D3D11_BOX box{from*stride,0,0,to*stride,1,1};
            context->UpdateSubresource(stream,0,&box,data,0,0);
        };
        write(positions.Get(),first,n,sizeof(Position),mesh.vertices.data()+first);
        write(surfaces.Get(),first,n,sizeof(Surface),mesh.surfaces.empty()?defaults.data():mesh.surfaces.data()+first);
        write(influences.Get(),first,n,sizeof(Influence),weights.data());
        write(indices.Get(),start,count,sizeof(UINT),mesh.indices.data()+start);
    }

    UINT row(RoomJoint joint) const {
        const auto& room=rooms.at(joint.room-1);
        if(joint.node>=room.source->motion->count()) throw std::runtime_error("Invalid room joint");
        return room.offset+joint.node;
    }
    MotionState::Modifier modifier(RoomJoint joint,int actor=-1) const {
        if(!joint.room && (actor<0 || static_cast<UINT>(actor)>=playback.size())) return {};
        const auto& mods=joint.room ? rooms.at(joint.room-1).cursor.state.modifiers :
                                      playback[static_cast<UINT>(actor)].modifiers;
        return joint.node<mods.size() ? mods[joint.node] : MotionState::Modifier{};
    }
    void shadowResources() {
        D3D11_TEXTURE2D_DESC texture{};
        texture.Width=texture.Height=materials::ShadowArea::resolution;
        texture.MipLevels=texture.ArraySize=texture.SampleDesc.Count=1;
        texture.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
        texture.Format=DXGI_FORMAT_R32_TYPELESS;
        ComPtr<ID3D11Texture2D> map;
        check(device->CreateTexture2D(&texture,nullptr,map.GetAddressOf()),"Cannot allocate actor shadows");
        D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format=DXGI_FORMAT_D32_FLOAT;
        dsv.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
        check(device->CreateDepthStencilView(map.Get(),&dsv,shadowDepth.GetAddressOf()),"Cannot bind shadow depth");
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format=DXGI_FORMAT_R32_FLOAT;
        srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MipLevels=1;
        check(device->CreateShaderResourceView(map.Get(),&srv,shadowInput.GetAddressOf()),"Cannot sample actor shadows");
        D3D11_SAMPLER_DESC s{};
        s.Filter=D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        s.ComparisonFunc=D3D11_COMPARISON_LESS_EQUAL;
        s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        s.MaxAnisotropy=1;
        check(device->CreateSamplerState(&s,shadowSampler.GetAddressOf()),"Cannot create shadow sampler");
    }
    void shadows(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* target,
                 Frame& view,const std::vector<Instance>& objects,double elapsed) {
        const auto area=materials::shadow_area(areaLights,{view.eye.x,view.eye.y,view.eye.z},
                                              {view.forward.x,view.forward.y,view.forward.z});
        // Defer both the map clear and the pass switch until we find a
        // caster. Otherwise the color shader skips all shadow texture reads.
        auto begin=[&](){
            view.shadowArea={area.center.x,area.center.y,area.center.z,1.f/area.extent};
            view.shadowSource={area.slope.x,area.slope.y,.62f*environment.shadowOpacity,1};
            ctx->UpdateSubresource(frame.Get(),0,nullptr,&view,0,0);
            constexpr float side=static_cast<float>(materials::ShadowArea::resolution);
            const D3D11_VIEWPORT square={0,0,side,side,0,1};
            const D3D11_RECT fullMap={0,0,LONG(side),LONG(side)};
            ctx->RSSetScissorRects(1,&fullMap);
            ctx->RSSetViewports(1,&square);
            ctx->OMSetRenderTargets(0,nullptr,shadowDepth.Get());
            ctx->ClearDepthStencilView(shadowDepth.Get(),D3D11_CLEAR_DEPTH,1,0);
            ctx->PSSetShader(nullptr,nullptr,0);
        };
        // Actor sections share a world transform and palette. Without a
        // pixel shader there is no reason to split at texture boundaries.
        const Draw* group=nullptr;
        UINT groupCount=0;
        auto flush=[&](){
            if(!group) return;
            auto data=group->data;
            placement[static_cast<UINT>(group->object)].apply(data);
            ctx->UpdateSubresource(material.Get(),0,nullptr,&data,0,0);
            ctx->DrawIndexed(groupCount,group->start,0);
            groupCount=0;
            group=nullptr;
        };
        for(const auto& draw:batches) {
            if(draw.object<0 || draw.decal || draw.blend==Blend::Add) continue;
            const auto id=static_cast<UINT>(draw.object);
            const auto& pose=objects[id];
            if(!visibleActors[id] || !rigs[id].castsShadow || (!pose.stunt && !area.contains(pose.origin,rigs[id].height)))
                continue;
            const auto mod=modifier(draw.joint,draw.object);
            if((mod.opacity>=0 ? mod.opacity : draw.data.surfaceMode.x)*pose.field.opacity<.5f) continue;
            if(!view.shadowSource.w) begin();
            if((draw.blend==Blend::Cutout || draw.blend==Blend::Alpha) && draw.inputs[0] && !draw.inputs[2]) {
                // Only masked sections need a pixel shader. Hair, fringes
                // and perforated trim must not cast a solid rectangle.
                flush();
                auto data=draw.data;
                placement[id].apply(data);
                draw.textureFrame(data,elapsed);
                ctx->UpdateSubresource(material.Get(),0,nullptr,&data,0,0);
                ctx->PSSetShader(meshPS.Get(),nullptr,0);
                ctx->PSSetShaderResources(0,1,draw.inputs.data());
                ctx->DrawIndexed(draw.count,draw.start,0);
                ctx->PSSetShader(nullptr,nullptr,0);
                continue;
            }
            if(!group || group->object!=draw.object || group->start+groupCount!=draw.start ||
               group->data.surfaceMode.w!=draw.data.surfaceMode.w) {
                flush();
                group=&draw;
            }
            groupCount+=draw.count;
        }
        if(!view.shadowSource.w) return;
        flush();
        const D3D11_VIEWPORT viewport={0,0,float(width),float(height),0,1};
        ctx->RSSetViewports(1,&viewport);
        ctx->RSSetScissorRects(1,&crop);
        ctx->OMSetRenderTargets(1,&target,depth.Get());
        ctx->PSSetShader(meshPS.Get(),nullptr,0);
        ctx->PSSetShaderResources(4,1,shadowInput.GetAddressOf());
        ctx->PSSetSamplers(2,1,shadowSampler.GetAddressOf());
        view.shadowSource.w=0;
    }
    void animateRooms(float time,const Visibility::Mask& seen) {
        for(auto& room:rooms)
            room.cursor.sample(*room.source,time,rows.data()+room.offset);
        for(std::size_t i=0;i<restLights.size();++i) {
            const auto& rest=restLights[i];
            if(!rest.joint.room) continue;
            const auto mod=modifier(rest.joint);
            auto& lamp=areaLights[i];
            lamp.origin=rows[row(rest.joint)].point(rest.origin);
            lamp.color=mod.color.x>=0 ? mod.color : rest.color;
            lamp.radius=mod.amount>=0 ? mod.amount : rest.radius;
        }
        for(std::size_t i=0;i<emitters.size();++i) {
            const auto& rest=restEmitters[i];
            auto& effect=emitters[i];
            const auto owner=static_cast<UINT>(rest.object);
            if((rest.areaRoom<seen.size() && !seen[rest.areaRoom]) ||
               (owner<visibleActors.size() && !visibleActors[owner])) {
                effect.life=0;
                continue;
            }
            effect.life=rest.life;
            UINT index=0;
            if(rest.joint.room) index=row(rest.joint);
            else {
                const auto actor=static_cast<UINT>(rest.object);
                if(actor>=rigs.size() || !rigs[actor].motion || rest.joint.node>=rigs[actor].motion->count()) continue;
                index=offsets[actor]-1+rest.joint.node;
            }
            const auto mod=modifier(rest.joint,rest.object);
            if(mod.opacity==0) {effect.life=0;continue;}
            const auto& node=rows[index];
            effect.origin=node.point(rest.origin);
            auto rotate=[&](Position p){return materials::sub(node.point(p),node.point({}));};
            effect.x=rotate(rest.x);effect.y=rotate(rest.y);effect.z=rotate(rest.z);
            effect.rate=mod.amount>=0 ? mod.amount : rest.rate;
            effect.velocity=mod.hasSpeed ? mod.speed : rest.velocity;
        }
    }

    void resize(UINT w, UINT h,bool offscreen) {
        const DXGI_FORMAT kind=!offscreen ? DXGI_FORMAT_UNKNOWN :
            (batches.empty() ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R11G11B10_FLOAT);
        if (width == w && height == h && kind==surfaceKind) return;
        // Drop old buffers before a 4K allocation. Retry on the next call if
        // allocation fails, keeping all size-independent resources intact.
        if(width!=w || height!=h) depth.Reset();
        width = height = 0;
        surface.Reset();
        surfaceInput.Reset();
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = w;
        desc.Height = h;
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        // The color-only camera filter never reads alpha. A packed positive
        // float target keeps HDR lighting at half the bandwidth. Signed
        // normals and linear depth still need four components in inspection.
        desc.Format = kind;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> texture;
        if (offscreen) {
            check(device->CreateTexture2D(&desc, nullptr, texture.GetAddressOf()), "Cannot allocate normal and depth texture");
            check(device->CreateRenderTargetView(texture.Get(), nullptr, surface.GetAddressOf()), "Cannot bind room surface");
            check(device->CreateShaderResourceView(texture.Get(), nullptr, surfaceInput.GetAddressOf()), "Cannot sample room surface");
        }
        if(!depth) {
            desc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
            desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
            check(device->CreateTexture2D(&desc, nullptr, texture.ReleaseAndGetAddressOf()), "Cannot allocate room depth");
            check(device->CreateDepthStencilView(texture.Get(), nullptr, depth.GetAddressOf()), "Cannot bind room depth");
        }
        surfaceKind=kind;
        width = w;
        height = h;
    }

    void spriteStream(ID3D11DeviceContext* ctx) {
        const UINT used=static_cast<UINT>(particles.vertices.size()*sizeof(materials::Vertex));
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(ctx->Map(sprites.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped),"Particle buffer unavailable");
        std::memcpy(mapped.pData,particles.vertices.data(),used);
        ctx->Unmap(sprites.Get(),0);
        const UINT stride=sizeof(materials::Vertex),start=0;
        ctx->IASetInputLayout(spriteLayout.Get());
        ctx->IASetVertexBuffers(0,1,sprites.GetAddressOf(),&stride,&start);
        ctx->RSSetState(twoSided.Get());
    }

    void foliage(ID3D11DeviceContext* ctx,const Frame& view,float elapsed) {
        if(!grass || !sprites) return;
        const auto image=textures.find(grass->texture);
        if(image==textures.end()) return;
        particles.foliage(*grass,{view.eye.x,view.eye.y,view.eye.z},{view.right.x,view.right.y,view.right.z},
                          {view.forward.x,view.forward.y,view.forward.z},elapsed);
        if(particles.vertices.empty()) return;
        spriteStream(ctx);
        Material card;
        card.tint.w=3; // Alpha-tested leaves write depth before translucent objects.
        card.features.x=1;
        card.surfaceMode.z=1;
        ctx->UpdateSubresource(material.Get(),0,nullptr,&card,0,0);
        ctx->PSSetShaderResources(0,1,image->second.GetAddressOf());
        ctx->Draw(static_cast<UINT>(particles.vertices.size()),0);
        const UINT stride=sizeof(Position),start=0;
        ctx->IASetInputLayout(layout.Get());
        ctx->IASetVertexBuffers(0,1,positions.GetAddressOf(),&stride,&start);
    }

    void effects(ID3D11DeviceContext* ctx,const Frame& view,const std::vector<Instance>& objects,float elapsed) {
        if(!sprites) return;
        auto xyz=[](const XMFLOAT4& a) {return Position{a.x,a.y,a.z};};
        particles.draw(emitters,objects,xyz(view.eye),xyz(view.right),xyz(view.up),xyz(view.forward),elapsed,view.forward.w);
        weapons.trails(particles);
        if(particles.vertices.empty()) return;
        spriteStream(ctx);
        Material sprite;
        sprite.tint.w=1;
        sprite.features.x=1;
        sprite.surfaceMode.y=1;
        ctx->UpdateSubresource(material.Get(),0,nullptr,&sprite,0,0);
        for(const auto& group:particles.draws) {
            const auto image=textures.find(*group.texture);
            if(image==textures.end()) continue;
            ID3D11ShaderResourceView* inputs[]={image->second.Get(),nullptr,nullptr};
            ctx->PSSetShaderResources(0,3,inputs);
            ctx->OMSetBlendState(group.additive ? additive.Get() : alpha.Get(),nullptr,0xffffffffu);
            ctx->Draw(static_cast<UINT>(group.count),static_cast<UINT>(group.first));
        }
    }

    void render(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* target,
                Frame view,const std::vector<Instance>& objects) {
        const double elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count();
        Visibility::Mask seen;
        if(visibility) seen=visibility->camera({view.eye.x,view.eye.y,view.eye.z},
                                               {view.forward.x,view.forward.y,view.forward.z});
        else seen.set();
        for(std::size_t i=0;i<objects.size();++i) {
            const auto& actor=objects[i];
            const bool world=actor.stunt || actor.clip.compare(0,3,"cut")==0;
            visibleActors[i]=actor.visible && (!visibility || world || visibility->actor(seen,actor.origin));
        }
        for(std::size_t i=0;i<rigs.size();++i) {
            if(!visibleActors[i] || !rigs[i].motion) continue;
            rigs[i].motion->sample(objects[i],static_cast<float>(elapsed),playback[i],rows.data()+offsets[i]-1);
        }
        animateRooms(static_cast<float>(elapsed),seen);
        view.weaponLights=weapons.sample(objects,visibleActors,offsets,rows,
            {view.eye.x,view.eye.y,view.eye.z},static_cast<float>(elapsed));
        for(std::size_t i=0;i<objects.size();++i) if(visibleActors[i]) {
            placement[i].update(objects[i]);
            auto center=objects[i].origin;
            center.z+=1;
            if(objects[i].stunt && i<playback.size() && playback[i].absolute.size()>2)
                center=materials::add(objects[i].origin,playback[i].absolute[2].point({}));
            actorLights[i]=materials::lighting(areaLights,center);
        }
        ctx->UpdateSubresource(palette.Get(),0,nullptr,rows.data(),0,0);
        ctx->VSSetShaderResources(0,1,paletteInput.GetAddressOf());
        ID3D11SamplerState* samplers[]={repeat.Get(),clamp.Get()};
        ctx->PSSetSamplers(0,2,samplers);
        if(shadowDepth) shadows(ctx,target,view,objects,elapsed);
        ctx->UpdateSubresource(frame.Get(),0,nullptr,&view,0,0);
        transparent.clear();
        const Draw* bound=nullptr;
        ID3D11ShaderResourceView* boundField=nullptr;
        Material constants;
        UINT pendingStart=0,pendingCount=0;
        auto flush=[&]() {
            if(pendingCount) ctx->DrawIndexed(pendingCount,pendingStart,0);
            pendingCount=0;
        };
        auto submit=[&](const Draw& draw,bool opaque) {
            auto data=draw.data;
            ID3D11ShaderResourceView* skinEffect=nullptr;
            if(draw.object>=0) {
                const auto& pose=objects[static_cast<UINT>(draw.object)];
                placement[static_cast<UINT>(draw.object)].apply(data);
                data.lights=actorLights[static_cast<UINT>(draw.object)];
                const auto& field=pose.field;
                if(!field.texture.empty() && draw.blend!=Blend::Add) {
                    auto effect=textures.find(field.texture);
                    if(effect!=textures.end()) {
                        const auto& [frames,fps]=cycles.at(field.texture);
                        const float slice=frames>1 ? std::floor(std::fmod(field.time*fps,float(frames))) : 0.f;
                        data.field={field.color.x,field.color.y,field.color.z,slice};
                        data.fieldUV={2,2,field.time*.19f,field.time*.43f};
                        skinEffect=effect->second.Get();
                    }
                }
            }
            if(draw.joint.room || draw.object>=0) {
                const auto mod=modifier(draw.joint,draw.object);
                if(mod.opacity>=0) data.surfaceMode.x=mod.opacity;
                if(mod.color.x>=0) {
                    data.emission.x=mod.color.x;
                    data.emission.y=mod.color.y;
                    data.emission.z=mod.color.z;
                }
            }
            if(draw.object>=0) data.surfaceMode.x*=objects[static_cast<UINT>(draw.object)].field.opacity;
            draw.textureFrame(data,elapsed);
            // Many PC models split a single material across adjacent
            // nodes. Join only contiguous visible triangles with identical
            // bindings and sampled constants. Keep alpha in depth order.
            const bool same=bound && !std::memcmp(&constants,&data,sizeof(Material));
            const bool sameImages=bound && bound->inputs==draw.inputs;
            if(opaque && same && sameImages && pendingStart+pendingCount==draw.start &&
               bound->normal==draw.normal && boundField==skinEffect && bound->decal==draw.decal) {
                pendingCount+=draw.count;
                return;
            }
            flush();
            if(!bound || bound->decal!=draw.decal)
                ctx->RSSetState(draw.decal ? decal.Get() : twoSided.Get());
            // Large rooms often change only the lightmap or diffuse image
            // between sections. Avoid resubmitting identical constants.
            if(!same) {
                ctx->UpdateSubresource(material.Get(),0,nullptr,&data,0,0);
                constants=data;
            }
            if(!sameImages) ctx->PSSetShaderResources(0,3,draw.inputs.data());
            if(!bound || bound->normal!=draw.normal) ctx->PSSetShaderResources(3,1,&draw.normal);
            if(!bound || boundField!=skinEffect) ctx->PSSetShaderResources(5,1,&skinEffect);
            bound=&draw;
            boundField=skinEffect;
            if(opaque) {pendingStart=draw.start;pendingCount=draw.count;}
            else ctx->DrawIndexed(draw.count,draw.start,0);
        };
        const auto& f=view.forward;
        // Precompute the two pairs of frustum planes once per camera.
        // The pillarbox trims the horizontal plane without moving the lens.
        struct Axis {
            float x,y,z,size2,extent;
            Axis(XMFLOAT4 a,float scale):x(a.x*scale),y(a.y*scale),z(a.z*scale),
                size2(x*x+y*y+z*z),extent(std::sqrt(size2*(1+size2))) {}
            bool outside(float dx,float dy,float dz,float depth,float radius) const {
                return std::abs(dx*x+dy*y+dz*z)>depth*size2+radius*extent;
            }
        };
        const Axis horizontal(view.right,float(crop.right-crop.left)/float(width)),vertical(view.up,1);
        for(std::size_t i=0;i<batches.size();++i) {
            const auto& draw=batches[i];
            if(!seen[draw.areaRoom] || (draw.object>=0 && !visibleActors[static_cast<UINT>(draw.object)])) continue;
            float opacity=draw.data.surfaceMode.x;
            auto center=draw.center;
            auto radius=draw.radius;
            bool unbounded=false;
            if(draw.joint.room || draw.object>=0) {
                const auto mod=modifier(draw.joint,draw.object);
                if(mod.opacity>=0) opacity=mod.opacity;
            }
            if(draw.object>=0) opacity*=objects[static_cast<UINT>(draw.object)].field.opacity;
            if(draw.joint.room || draw.rigid) {
                const auto index=draw.rigid ? offsets[static_cast<UINT>(draw.object)]-1+draw.joint.node : row(draw.joint);
                const auto& node=rows[index];
                center=node.point(center);
                const auto& m=node.m[0];
                radius*=std::sqrt(m[0]*m[0]+m[1]*m[1]+m[2]*m[2]);
            } else if(draw.object>=0 && draw.data.rotation.w>0) {
                const auto base=offsets[static_cast<UINT>(draw.object)]-1;
                unbounded=!draw.skin.sample(rows.data()+base,center,radius);
            }
            if(opacity<=0) continue;
            if(draw.object>=0) center=placement[static_cast<UINT>(draw.object)].world(center);
            const float x=center.x-view.eye.x,y=center.y-view.eye.y,z=center.z-view.eye.z;
            const float viewDepth=f.x*x+f.y*y+f.z*z;
            if(!unbounded && (viewDepth+radius<view.eye.w || viewDepth-radius>view.forward.w)) continue;
            if(!unbounded && ((view.display.z==0 && horizontal.outside(x,y,z,viewDepth,radius)) ||
                              vertical.outside(x,y,z,viewDepth,radius))) continue;
            if(draw.blend==Blend::Add || draw.blend==Blend::Alpha || opacity<1)
                transparent.emplace_back(-viewDepth,i);
            else submit(draw,true);
        }
        flush();
        foliage(ctx,view,static_cast<float>(elapsed));
        bound=nullptr;
        std::sort(transparent.begin(),transparent.end());
        ctx->OMSetDepthStencilState(transparentDepth.Get(),0);
        for(const auto& item:transparent) {
            const auto& draw=batches[item.second];
            if(!bound || (bound->blend==Blend::Add)!=(draw.blend==Blend::Add))
                ctx->OMSetBlendState(draw.blend==Blend::Add ? additive.Get() : alpha.Get(),nullptr,0xffffffffu);
            submit(draw,false);
        }
        effects(ctx,view,objects,static_cast<float>(elapsed));
        ID3D11ShaderResourceView* nulls[6]{};
        ctx->PSSetShaderResources(0,6,nulls);
        ctx->VSSetShaderResources(0,1,nulls);
        ctx->OMSetBlendState(nullptr,nullptr,0xffffffffu);
        ctx->OMSetDepthStencilState(nullptr,0);
    }
};

RoomView::RoomView() = default;
RoomView::~RoomView() = default;
void RoomView::reset() noexcept { impl_.reset(); }

void RoomView::load(ID3D11Device* device, const std::filesystem::path& root, const Geometry& mesh) {
    if (!device || mesh.vertices.empty() || mesh.indices.empty() || mesh.indices.size() % 3 != 0 ||
        mesh.vertices.size() > UINT32_MAX / sizeof(Surface) || mesh.indices.size() > UINT32_MAX / sizeof(uint32_t) ||
        ((!mesh.surfaces.empty() || !mesh.textures.empty()) && mesh.surfaces.size()!=mesh.vertices.size()))
        throw std::runtime_error("Invalid room geometry");
    for (const auto index : mesh.indices)
        if (index >= mesh.vertices.size()) throw std::runtime_error("Out-of-range room vertex");

    auto next = std::make_unique<Impl>();
    next->device = device;
    const Impl* previous=impl_ && mesh.cache && impl_->identity.lock()==mesh.cache &&
        impl_->device.Get()==device ? impl_.get() : nullptr;
    next->identity=mesh.cache;
    next->streams(mesh,previous);
    next->weapons.load(mesh);
    if(previous) {
        next->width=previous->width; next->height=previous->height;
        next->depth=previous->depth; next->surface=previous->surface;
        next->surfaceInput=previous->surfaceInput;
        next->surfaceKind=previous->surfaceKind;
    }
    next->grass=mesh.grass;
    const bool particles=!mesh.emitters.empty() || mesh.textures.count("fx_spark") || next->weapons.count() || mesh.grass;
    if(previous && (!particles || previous->sprites)) {
        next->frame=previous->frame;next->material=previous->material;
        next->meshVS=previous->meshVS;next->meshPS=previous->meshPS;
        next->lightVS=previous->lightVS;next->lightPS=previous->lightPS;
        next->layout=previous->layout;next->spriteLayout=previous->spriteLayout;
        next->sprites=previous->sprites;
        next->twoSided=previous->twoSided;next->decal=previous->decal;
        next->repeat=previous->repeat;next->clamp=previous->clamp;
        next->alpha=previous->alpha;next->additive=previous->additive;
        next->transparentDepth=previous->transparentDepth;
    } else {
        next->frame = buffer(device, D3D11_BIND_CONSTANT_BUFFER, sizeof(Frame), nullptr);
        next->material = buffer(device,D3D11_BIND_CONSTANT_BUFFER,sizeof(Material),nullptr);
        const auto vs = shader(root / L"RoomMeshVS.cso");
        const auto ps = shader(root / L"RoomMeshPS.cso");
        const auto lightVS = shader(root / L"RoomLightVS.cso");
        const auto lightPS = shader(root / L"RoomLightPS.cso");
        check(device->CreateVertexShader(vs.data(), vs.size(), nullptr, next->meshVS.GetAddressOf()), "Cannot create room vertex shader");
        check(device->CreatePixelShader(ps.data(), ps.size(), nullptr, next->meshPS.GetAddressOf()), "Cannot create room pixel shader");
        check(device->CreateVertexShader(lightVS.data(), lightVS.size(), nullptr, next->lightVS.GetAddressOf()), "Cannot create lighting vertex shader");
        check(device->CreatePixelShader(lightPS.data(), lightPS.size(), nullptr, next->lightPS.GetAddressOf()), "Cannot create lighting pixel shader");
        const D3D11_INPUT_ELEMENT_DESC attrs[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,1,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32B32A32_FLOAT,1,12,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"BLENDINDICES",0,DXGI_FORMAT_R16G16B16A16_UINT,2,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,2,8,D3D11_INPUT_PER_VERTEX_DATA,0}
        };
        check(device->CreateInputLayout(attrs,5,vs.data(),vs.size(),next->layout.GetAddressOf()), "Cannot create room input layout");
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        raster.ScissorEnable = TRUE;
        check(device->CreateRasterizerState(&raster, next->twoSided.GetAddressOf()), "Cannot create two-sided room state");
        raster.DepthBias=-2;
        raster.SlopeScaledDepthBias=-.5f;
        check(device->CreateRasterizerState(&raster,next->decal.GetAddressOf()),"Cannot create decal state");
        if(particles) {
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth=static_cast<UINT>(materials::Particles::limit*sizeof(materials::Vertex));
            desc.Usage=D3D11_USAGE_DYNAMIC;
            desc.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
            desc.BindFlags=D3D11_BIND_VERTEX_BUFFER;
            check(device->CreateBuffer(&desc,nullptr,next->sprites.GetAddressOf()),"Cannot create particle buffer");
            // Sprite corners arrive as one interleaved stream.
            D3D11_INPUT_ELEMENT_DESC vertices[]={
                {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
                {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0},
                {"TEXCOORD",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,24,D3D11_INPUT_PER_VERTEX_DATA,0},
                {"BLENDINDICES",0,DXGI_FORMAT_R16G16B16A16_UINT,0,40,D3D11_INPUT_PER_VERTEX_DATA,0},
                {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,48,D3D11_INPUT_PER_VERTEX_DATA,0}
            };
            check(device->CreateInputLayout(vertices,5,vs.data(),vs.size(),next->spriteLayout.GetAddressOf()),
                  "Cannot create particle input layout");
        }
        next->repeat=sampler(device,false); next->clamp=sampler(device,true);
        next->alpha=blending(device,false); next->additive=blending(device,true);
        D3D11_DEPTH_STENCIL_DESC ds{};
        ds.DepthEnable=TRUE;
        ds.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
        ds.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
        check(device->CreateDepthStencilState(&ds,next->transparentDepth.GetAddressOf()),"Cannot set transparent depth");
    }
    next->instances=mesh.instances;
    next->visibility=mesh.visibility;
    next->visibleActors.resize(mesh.instances.size());
    next->placement.resize(mesh.instances.size());
    next->environment=mesh.environment;
    if(mesh.environment.shadowOpacity>0 && std::any_of(mesh.rigs.begin(),mesh.rigs.end(),
        [](const Geometry::Rig& rig){return rig.castsShadow;})) {
        if(previous && previous->shadowDepth) {
            next->shadowDepth=previous->shadowDepth;
            next->shadowInput=previous->shadowInput;
            next->shadowSampler=previous->shadowSampler;
        } else next->shadowResources();
    }
    next->areaLights=mesh.lights;
    next->actorLights.resize(mesh.instances.size());
    next->emitters=mesh.emitters;
    if(!next->rooms.empty()) next->restLights=mesh.lights;
    next->restEmitters=mesh.emitters;
    if(!mesh.textures.empty() || !mesh.instances.empty() || !mesh.roomMotions.empty()) {
        next->batches.reserve(mesh.sections.size());
        next->firstBatch.assign(mesh.rigs.size(),mesh.sections.size());
        for(const auto& pair:mesh.textures) {
            next->cycles.emplace(pair.first,std::make_pair(pair.second.slices,pair.second.fps));
            if(previous) {
                const auto retained=previous->textures.find(pair.first);
                if(retained!=previous->textures.end()) {
                    next->textures.emplace(pair.first,retained->second);
                    continue;
                }
            }
            next->textures.emplace(pair.first,upload(device,pair.second));
        }
        std::size_t at=0;
        for(const auto& part:mesh.sections) {
            if(part.start!=at || !part.count || part.count%3 || part.count>mesh.indices.size()-at ||
               (part.object>=0 && static_cast<unsigned>(part.object)>=mesh.instances.size()))
                throw std::runtime_error("Invalid room mesh section");
            Draw draw;
            draw.start=part.start; draw.count=part.count;
            draw.areaRoom=part.areaRoom<=512 ? part.areaRoom : 0;
            draw.object=part.object;
            draw.joint=part.joint;
            draw.scrollU=part.scrollU;draw.scrollV=part.scrollV;
            draw.jitter=part.jitter;draw.jitterSpeed=part.jitterSpeed;
            draw.data.surfaceMode.z=part.fog ? 1.f : 0.f;
            draw.data.surfaceMode.w=part.cockpit && part.background ? 1.f : 0.f;
            draw.data.emission={part.emission.x,part.emission.y,part.emission.z,part.cockpit ? 1.f : 0.f};
            if(part.object>=0 && part.base.compare(0,8,"w_lsabre")==0) draw.data.emission={1,1,1,1};
            draw.data.rotation.z=draw.object>=0 ? 1.f : 0.f;
            if(draw.object>=0) draw.data.rotation.w=static_cast<float>(next->offsets[static_cast<UINT>(draw.object)]);
            else if(part.joint.room) {
                draw.data.rotation.w=static_cast<float>(next->row(part.joint)+1);
            }
            auto& modes=draw.data.features;
            if(auto base=mesh.textures.find(part.base);base!=mesh.textures.end() && !base->second.cube) {
                const auto& image=base->second;
                draw.blend=part.materialBlend(image);
                modes.x=draw.blend!=image.blend ? 2.f : 1.f;
                modes.w=image.clamp ? 1.f : 0.f;
                draw.inputs[0]=next->textures.at(base->first).Get();
                draw.frames=image.slices; draw.fps=image.fps;
                draw.decal=image.decal;
                const auto env=mesh.textures.find(image.environment);
                if(env!=mesh.textures.end() && env->second.cube) {
                    modes.z=1;
                    draw.inputs[2]=next->textures.at(env->first).Get();
                }
                if(image.waterAlpha>=0) {
                    draw.data.bump.x=image.waterAlpha;
                    if(image.waterAlpha<1) draw.blend=Blend::Alpha;
                }
                const auto normal=mesh.textures.find(image.bump);
                if(normal!=mesh.textures.end() && !normal->second.cube) {
                    draw.normal=next->textures.at(normal->first).Get();
                    draw.data.bump.z=normal->second.bumpScale;
                    draw.data.bump.w=1;
                    draw.bumpFrames=normal->second.slices;
                    draw.bumpFps=normal->second.fps;
                }
            }
            if(auto lm=mesh.textures.find(part.lightmap);lm!=mesh.textures.end() && !lm->second.cube) {
                modes.y=1;
                draw.inputs[1]=next->textures.at(lm->first).Get();
            }
            if(part.opacity<1 && draw.blend==Blend::Opaque && !part.solidSkin) draw.blend=Blend::Alpha;
            draw.data.surfaceMode.x=part.opacity;
            draw.data.tint={part.tint.x,part.tint.y,part.tint.z,float(static_cast<int>(draw.blend))};
            const auto actor=static_cast<UINT>(draw.object);
            const auto* rig=actor<mesh.rigs.size() ? &mesh.rigs[actor] : nullptr;
            const auto batch=next->batches.size();
            if(rig && next->firstBatch[actor]==mesh.sections.size()) next->firstBatch[actor]=batch;
            // The room prefix is immutable. Unchanged rigs also reference
            // the same bind stream, even when a different actor's new gear
            // moves their sections. Rebind all current textures and offsets.
            if(previous) {
                auto prior=previous->batches.size();
                if(draw.object<0 && draw.start<previous->roomIndices && previous->roomIndices==next->roomIndices)
                    prior=batch;
                else if(rig && rig->motion && actor<previous->rigs.size() &&
                        previous->rigs[actor].motion==rig->motion && actor<previous->firstBatch.size())
                    prior=previous->firstBatch[actor]+(batch-next->firstBatch[actor]);
                if(prior<previous->batches.size()) {
                    const auto& old=previous->batches[prior];
                    if(old.object==draw.object && old.count==draw.count && old.joint.node==draw.joint.node) {
                        draw.rigid=old.rigid;
                        draw.center=old.center;
                        draw.radius=old.radius;
                        draw.skin=old.skin;
                        at+=draw.count;
                        next->batches.push_back(std::move(draw));
                        continue;
                    }
                }
            }
            Position lo=mesh.vertices[mesh.indices[at]],hi=lo;
            draw.rigid=rig && rig->motion && draw.joint.node<rig->motion->count();
            const auto end=at+part.count;
            while(at<end) {
                const auto index=mesh.indices[at++];
                if(draw.rigid) {
                    const auto& weights=rig->motion->influences();
                    const auto local=index-rig->first;
                    draw.rigid=local<weights.size() && weights[local].weights[0]==1.f &&
                               weights[local].nodes[0]==draw.joint.node;
                }
                const auto& p=mesh.vertices[index];
                lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
                hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
            }
            draw.center={(lo.x+hi.x)/2,(lo.y+hi.y)/2,(lo.z+hi.z)/2};
            const float x=hi.x-lo.x,y=hi.y-lo.y,z=hi.z-lo.z;
            draw.radius=.5f*std::sqrt(x*x+y*y+z*z)+.001f;
            if(rig && rig->motion && !draw.rigid) draw.skin.build(mesh,part,*rig);
            next->batches.push_back(std::move(draw));
        }
        if(at!=mesh.indices.size()) throw std::runtime_error("Incomplete scene batch coverage");
    }
    impl_ = std::move(next);
}

void RoomView::draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target,
                    unsigned width, unsigned height, const RoomCamera& camera,
                    const std::vector<Instance>* objects,bool classic,bool paused) {
    if (!width || !height) return;
    if (!ctx || !target || !ready()) throw std::runtime_error("Missing room render target or geometry");
    auto& r = *impl_;
    const auto& env=r.environment;
    const bool filter=!r.batches.empty() && camera.effect>=0 &&
        static_cast<std::size_t>(camera.effect)<env.video.size();
    const bool offscreen=filter || r.batches.empty();
    if(objects && objects->size()!=r.instances.size()) throw std::runtime_error("Scene poses do not match models");
    const LONG inset=classic?LONG(width/8):0;
    if(!paused||width!=r.width||height!=r.height||inset!=r.crop.left){
        r.pausedFrame.Reset();
        r.triedPause=false;
    }else if(r.pausedFrame){
        ComPtr<ID3D11Resource> back;
        target->GetResource(&back);
        ctx->CopyResource(back.Get(),r.pausedFrame.Get());
        return;
    }
    r.crop={inset,0,LONG(width)-inset,LONG(height)};
    r.resize(width, height,offscreen);
    auto data = makeFrame(camera, width, height);
    const auto ambient=env.ambient;
    const float average=(ambient.x+ambient.y+ambient.z)/3.f;
    if(average>.001f)
        data.atmosphere={1+ambient.x-average,1+ambient.y-average,1+ambient.z-average,0};
    if(env.fogFar>env.fogNear+.01f) {
        data.fogData={env.fog.x,env.fog.y,env.fog.z,env.fogNear};
        data.atmosphere.w=1/(env.fogFar-env.fogNear);
    }
    if(filter) {
        const auto& fx=env.video[static_cast<std::size_t>(camera.effect)];
        data.filterTint={fx.tint.x,fx.tint.y,fx.tint.z,fx.saturation};
        data.display.x=fx.scanNoise ? 1.f : 0.f;
        data.display.y=std::chrono::duration<float>(std::chrono::steady_clock::now()-r.began).count();
    }
    const D3D11_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
    const UINT strides[]={sizeof(Position),sizeof(Surface),sizeof(Influence)}, offsets[3]{};
    ID3D11Buffer* buffers[]={r.positions.Get(),r.surfaces.Get(),r.influences.Get()};
    const float clear[4]{};
    ctx->RSSetViewports(1, &viewport);
    // The inspection shader samples depth up to 18 pixels beyond the
    // visible edge. Leave its source uncropped, then clip the final pass.
    const D3D11_RECT full={0,0,LONG(width),LONG(height)};
    ctx->RSSetScissorRects(1,r.batches.empty()?&full:&r.crop);
    ctx->RSSetState(r.twoSided.Get());
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffffu);
    ctx->OMSetDepthStencilState(nullptr, 0);
    ID3D11RenderTargetView* destination=offscreen ? r.surface.Get() : target;
    const float background[4]={.013f,.021f,.032f,1.f};
    ctx->OMSetRenderTargets(1,&destination,r.depth.Get());
    ctx->ClearRenderTargetView(destination,r.batches.empty() ? clear : background);
    ctx->ClearDepthStencilView(r.depth.Get(), D3D11_CLEAR_DEPTH, 1.f, 0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->IASetInputLayout(r.layout.Get());
    ctx->IASetVertexBuffers(0,3,buffers,strides,offsets);
    ctx->IASetIndexBuffer(r.indices.Get(), DXGI_FORMAT_R32_UINT, 0);
    ctx->VSSetConstantBuffers(0, 1, r.frame.GetAddressOf());
    ctx->PSSetConstantBuffers(0, 1, r.frame.GetAddressOf());
    ctx->VSSetConstantBuffers(1, 1, r.material.GetAddressOf());
    ctx->PSSetConstantBuffers(1, 1, r.material.GetAddressOf());
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->VSSetShader(r.meshVS.Get(), nullptr, 0);
    ctx->PSSetShader(r.meshPS.Get(), nullptr, 0);
    if(!r.batches.empty()) {
        r.render(ctx,destination,data,objects ? *objects : r.instances);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        if(!filter) {
            if(paused)r.capture(ctx,target);
            return;
        }
    } else {
        ctx->UpdateSubresource(r.frame.Get(),0,nullptr,&data,0,0);
        ID3D11SamplerState* samplers[]={r.repeat.Get(),r.clamp.Get()};
        ctx->PSSetSamplers(0,2,samplers);
        Material fallback{};
        ctx->UpdateSubresource(r.material.Get(),0,nullptr,&fallback,0,0);
        ctx->DrawIndexed(r.count, 0, 0);
    }

    // Keep the full viewport for projection and texture reads. The UI
    // paints solid black over the two excluded columns after composition.
    ctx->RSSetScissorRects(1,&r.crop);
    ctx->OMSetRenderTargets(1, &target, nullptr);
    ctx->IASetInputLayout(nullptr);
    ctx->VSSetShader(r.lightVS.Get(), nullptr, 0);
    ctx->PSSetShader(r.lightPS.Get(), nullptr, 0);
    ctx->PSSetShaderResources(0, 1, r.surfaceInput.GetAddressOf());
    ctx->Draw(3, 0);
    ID3D11ShaderResourceView* empty = nullptr;
    ctx->PSSetShaderResources(0, 1, &empty);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    if(paused)r.capture(ctx,target);
}
} // namespace k1
