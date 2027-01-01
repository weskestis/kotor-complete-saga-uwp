// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "display.hpp"
#include <Windows.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>

namespace k1::ui {
using Microsoft::WRL::ComPtr;
constexpr unsigned W=1920, H=1080;
constexpr unsigned paper=0xe5f0f4, dim=0x92adbd, mint=0x63e2cd, gold=0xffc279, bg=0x071424;
inline void check(HRESULT h) {
    if(SUCCEEDED(h))return;
#ifdef __cplusplus_winrt
    throw Platform::Exception::CreateException(h);
#else
    throw std::runtime_error("Direct2D or DirectWrite failed: "+std::to_string(static_cast<long>(h)));
#endif
}
using std::string;
inline std::wstring wide(const string& s) {
    const int n=MultiByteToWideChar(CP_UTF8,0,s.c_str(),-1,nullptr,0);
    if(n<2) return L"";
    std::wstring u(n,L'\0');
    MultiByteToWideChar(CP_UTF8,0,s.c_str(),-1,&u[0],n);
    u.pop_back();
    return u;
}

struct Overlay {
    ComPtr<ID2D1DeviceContext> d2;
    ComPtr<IDWriteFactory> fonts;
    ComPtr<ID2D1SolidColorBrush> brush;
    std::map<int,ComPtr<IDWriteTextFormat>> formats;
    UiViewport viewport{DisplayMode{}};
    void init_text(){
        check(d2->CreateSolidColorBrush(D2D1::ColorF(paper),&brush));
        check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(fonts.GetAddressOf())));
    }
    void apply_ui() {
        const auto matrix=D2D1::Matrix3x2F::Scale(viewport.scale,viewport.scale,D2D1::Point2F(W*.5f,H*.5f));
        d2->SetTransform(&matrix);
    }
    void begin_ui(const DisplayMode& mode){
        viewport=UiViewport(mode);
        apply_ui();
    }
    void finish_ui(){
        d2->SetTransform(D2D1::Matrix3x2F::Identity());
        if(viewport.inset>0){
            // Mask the outer columns of the same 3D projection. This gives
            // a narrower horizontal FOV without stretching or changing aim.
            fill(0,0,viewport.inset,H,0);
            fill(W-viewport.inset,0,viewport.inset,H,0);
        }
    }
    void fill(float x,float y,float w,float h,unsigned c,float a=1.f) {
        brush->SetColor(D2D1::ColorF(c,a));
        auto rect=D2D1::RectF(x,y,x+w,y+h);
        // Scene fades, dimmers and dialogue bars bleed to the image edge.
        // Keep normal panels, icon positions and text in the TV-safe area.
        if(x==0&&w==W&&viewport.scale<1){
            rect.left=-viewport.x(0)/viewport.scale;
            rect.right=W-rect.left;
            if(y<=0)rect.top=-viewport.y(0)/viewport.scale;
            if(y+h>=H-.01f)rect.bottom=H+viewport.y(0)/viewport.scale;
        }
        d2->FillRectangle(rect,brush.Get());
    }
    using LineKey=std::tuple<int,float,bool,string>;
    std::map<LineKey,ComPtr<IDWriteTextLayout>> lines;
    IDWriteTextLayout* single_line(int size,const string& s,float width,bool center){
        const LineKey key{size,width,center,s};
        if(auto it=lines.find(key);it!=lines.end())return it->second.Get();
        if(lines.size()>=256)lines.clear();
        auto& fmt=formats[size];
        if(!fmt){
            check(fonts->CreateTextFormat(L"Segoe UI",nullptr,size>=32?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,float(size),L"en-US",&fmt));
            check(fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
        }
        auto u=wide(s);
        for(auto& c:u)if(c==L'\r'||c==L'\n'||c==L'\t')c=L' ';
        const auto n=static_cast<UINT32>(u.size());
        ComPtr<IDWriteTextLayout> line;
        check(fonts->CreateTextLayout(u.data(),n,fmt.Get(),width,size*1.38f,&line));
        DWRITE_TEXT_METRICS metrics{};
        check(line->GetMetrics(&metrics));
        if(metrics.width>width&&n){
            // Keep a readable minimum and trim only truly oversized names.
            const float floor=std::min(float(size),std::max(20.f,size*.76f));
            const float fit=std::max(floor,std::floor(size*(width-1)/metrics.width));
            check(line->SetFontSize(fit,DWRITE_TEXT_RANGE{0,n}));
            check(line->GetMetrics(&metrics));
            if(metrics.width>width){
                ComPtr<IDWriteInlineObject> ellipsis;
                check(fonts->CreateEllipsisTrimmingSign(line.Get(),&ellipsis));
                const DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
                check(line->SetTrimming(&trim,ellipsis.Get()));
            }
        }
        if(center)check(line->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER));
        check(line->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
        return lines.emplace(key,std::move(line)).first->second.Get();
    }
    void label(float x,float y,int size,unsigned color,const string& s,float width=1580,bool center=false){
        width=std::min(width,W-x);
        if(s.empty()||width<=0)return;
        auto line=single_line(size,s,width,center);
        brush->SetColor(D2D1::ColorF(color));
        d2->DrawTextLayout(D2D1::Point2F(x,y),line,brush.Get(),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    void centered(float y,int size,unsigned color,const string& s,float center=W/2.f,float width=W-246.f){
        label(center-width*.5f,y,size,color,s,width,true);
    }
    struct TextBox {
        ComPtr<IDWriteTextLayout> layout;
        float pixels=0;
    };
    std::map<std::pair<int,string>,TextBox> layouts;
    float scroll_offset=0,scroll_by=0;
    string scrolling;
    TextBox measure(int size,const string& text,float width){
        if(text.empty())return {};
        const auto key=std::make_pair(size*10000+int(width),text);
        if(auto it=layouts.find(key);it!=layouts.end())return it->second;
        if(layouts.size()>=96)layouts.clear();
        auto& fmt=formats[-size];
        if(!fmt){
            check(fonts->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,float(size),L"en-US",&fmt));
            check(fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP));
        }
        auto u=wide(text);
        auto& box=layouts[key];
        check(fonts->CreateTextLayout(u.data(),static_cast<UINT32>(u.size()),fmt.Get(),
                                      width,32000.f,box.layout.GetAddressOf()));
        DWRITE_TEXT_METRICS stats{};
        check(box.layout->GetMetrics(&stats));
        box.pixels=std::ceil(stats.height);
        return box;
    }
    void paragraph(float x,float y,int size,unsigned color,const string& s,float width,float height,bool scroll=false){
        if(s.empty())return;
        auto box=measure(size,s,width);
        float offset=0;
        if(scroll){
            if(s!=scrolling){scroll_offset=0;scrolling=s;}
            auto limit=std::max(0.f,box.pixels-height);
            offset=scroll_offset=std::clamp(scroll_offset+scroll_by,0.f,limit);
            if(limit>0){
                float thumb=std::max(12.f,height*height/box.pixels);
                fill(x+width+8,y,3,height,0x294755);
                fill(x+width+7,y+(height-thumb)*offset/limit,5,thumb,mint);
            }
        }
        brush->SetColor(D2D1::ColorF(color));
        d2->PushAxisAlignedClip(D2D1::RectF(x,y,x+width,y+height),D2D1_ANTIALIAS_MODE_ALIASED);
        d2->DrawTextLayout(D2D1::Point2F(x,y-offset),box.layout.Get(),brush.Get());
        d2->PopAxisAlignedClip();
    }
    void choice(float x,float y,float w,const string& s,bool focus,bool enabled=true,float textWidth=1920){
        if(focus){fill(x,y,w,54,0x163b4b,.96f);fill(x,y,5,54,mint);}
        label(x+19,y+6,29,enabled?(focus?mint:paper):dim,s,std::min(textWidth,w-32));
    }
    void divider(float x,float y,float width){fill(x,y,width,1,0x406475);}
    void meter(float x,float y,float w,int value,int total,unsigned color){
        fill(x,y,w,8,0x22384b);
        fill(x,y,w*std::clamp(float(value)/std::max(1,total),0.f,1.f),8,color);
    }
    void status_line(const string& notice,const string& counter){
        if(!notice.empty()){
            const float w=counter.empty()?1740.f:1128.f;
            fill(90,8,w,48,0x0b2435);
            label(108,13,26,gold,notice,w-36);
        }
        if(!counter.empty()){
            fill(1234,8,596,48,0x06131e,.88f);
            label(1252,14,24,mint,counter,560);
        }
    }
    void heading(const string& group,const string& title,const string& hints){
        fill(90,65,1740,950,bg,.95f);
        fill(90,65,1740,3,mint);
        label(148,103,23,mint,group,410);
        label(146,142,51,paper,title,1626);
        divider(148,232,1624);
        divider(148,914,1624);
        label(148,937,26,dim,hints,1624);
    }
    void pause_choices(const string& location,std::size_t selected,const string& slot,bool canSave,bool canLoad){
        heading("PAUSED",location,"A    Select             Left / Right    Save slot             B    Return");
        const string labels[]={"Resume","Inventory","Party","Journal","Save     "+slot,"Load     "+slot,"Options","Main menu"};
        for(std::size_t i=0;i<8;++i)
            choice(148,292+68.f*i,730,labels[i],selected==i,i==5?canLoad:i!=4||canSave);
    }
    void display_choices(const DisplayMode& mode,const DisplayMode& active,std::size_t row){
        using std::to_string;
        const char* names[]={"Render resolution","Frame rate target","Vertical sync","Frame counter","Aspect ratio","UI safe area"};
        const string values[]={to_string(mode.width)+" x "+to_string(mode.height),
            to_string(mode.hz)+" FPS",mode.interval?"On":"Off",mode.counter?"On":"Off",
            mode.classic?"4:3  Classic":"16:9  Widescreen",to_string(mode.safe_percent)+"%"};
        constexpr int count=Profile::Count-Profile::Resolution;
        static_assert(sizeof(names)/sizeof(*names)==count&&sizeof(values)/sizeof(*values)==count);
        for(int i=0;i<count;++i){
            const float y=259+67.f*i;
            const bool focus=row==std::size_t(i+Profile::Resolution);
            choice(152,y,710,names[i],focus);
            label(1110,y+5,31,focus?mint:paper,values[i],626);
        }
        divider(148,682,1624);
        label(166,707,24,mint,"CURRENT RENDERING");
        label(166,747,31,paper,to_string(active.width)+" x "+to_string(active.height)+"     /     "+
                to_string(active.hz)+" FPS target     /     "+(active.interval?"Sync on":"Sync off")+
                (active.classic?"     /     4:3":"     /     16:9")+"     /     UI "+to_string(active.safe_percent)+"%");
        const char* help=row==Profile::AspectRatio?
            "16:9 fills a widescreen TV. Classic keeps the center of the scene with black bars at the sides. Movies keep their original proportions.":
            row==Profile::SafeArea?
            "If the corners are cut off on your TV, lower the UI size until you can see all four marks. This keeps the game view and aim unchanged.":
            "Press B to apply. The counter measures app frames. Actual output depends on the Xbox and TV. Lower the resolution if movement stutters.";
        paragraph(166,812,25,dim,help,1530,88);
        if(row==Profile::SafeArea){
            for(float x:{15.f,W-15.f})for(float y:{15.f,H-15.f}){
                fill(x<W*.5f?x:x-39,y< H*.5f?y:y-4,39,4,mint);
                fill(x<W*.5f?x:x-4,y< H*.5f?y:y-39,4,39,mint);
            }
        }
    }
};
} // namespace k1::ui
