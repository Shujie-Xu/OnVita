#undef NDEBUG
#include "krkrvita/image_scale.hpp"

#include <cassert>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <vector>
using tjhandle = void*;
tjhandle tjInitDecompress();
int tjDestroy(tjhandle);
int tjDecompressHeader3(tjhandle,const unsigned char*,unsigned long,int*,int*,int*,int*);
int tjDecompress2(tjhandle,const unsigned char*,unsigned long,unsigned char*,int,int,int,int,int);
constexpr int TJPF_RGBA=7, TJFLAG_FASTDCT=2048;

using tjs_uint = unsigned;
using tjs_int = int;
using tjs_uint32 = std::uint32_t;
namespace cocos2d { class Texture2D {}; }
namespace TVPTextureFormat { enum e { Gray=1, RGBA=4 }; }
struct tTVPRect {
    int left=0, top=0, right=0, bottom=0;
    tTVPRect() = default;
    tTVPRect(int l,int t,int r,int b):left(l),top(t),right(r),bottom(b) {}
    int get_width() const { return right-left; }
    int get_height() const { return bottom-top; }
};
class iTVPSoftwareTexture2D {
protected:
    int Width, Height;
public:
    iTVPSoftwareTexture2D(int w,int h):Width(w),Height(h) {}
    virtual ~iTVPSoftwareTexture2D() = default;
    unsigned GetWidth() const { return Width; }
    unsigned GetHeight() const { return Height; }
    virtual unsigned GetInternalWidth() const { return Width; }
    virtual unsigned GetInternalHeight() const { return Height; }
    virtual TVPTextureFormat::e GetFormat() const = 0;
    virtual size_t GetBitmapSize() = 0;
    virtual bool IsStatic() = 0;
    virtual bool IsOpaque() = 0;
    virtual int GetPitch() const = 0;
    virtual const void* GetScanLineForRead(unsigned) = 0;
    virtual void* GetScanLineForWrite(unsigned) = 0;
    virtual uint32_t GetPoint(int,int) = 0;
    virtual void SetPoint(int,int,uint32_t) = 0;
    virtual void Update(const void*,TVPTextureFormat::e,int,const tTVPRect&) = 0;
    virtual cocos2d::Texture2D* GetAdapterTexture(cocos2d::Texture2D*) = 0;
};
using iTVPTexture2D = iTVPSoftwareTexture2D;
class tTVPSoftwareTexture2D : public iTVPSoftwareTexture2D {
    std::vector<uint32_t> data_;
    int pitch_;
public:
    tTVPSoftwareTexture2D(const void*,int,unsigned w,unsigned h,TVPTextureFormat::e)
        :iTVPSoftwareTexture2D(w,h),data_(((w+3)&~3u)*h),pitch_(((w+3)&~3u)*4) {}
    TVPTextureFormat::e GetFormat() const override { return TVPTextureFormat::RGBA; }
    size_t GetBitmapSize() override { return data_.size()*4; }
    bool IsStatic() override { return false; }
    bool IsOpaque() override { return false; }
    int GetPitch() const override { return pitch_; }
    const void* GetScanLineForRead(unsigned row) override { return data_.data()+row*pitch_/4; }
    void* GetScanLineForWrite(unsigned row) override { return data_.data()+row*pitch_/4; }
    uint32_t GetPoint(int x,int y) override { return data_.at(y*pitch_/4+x); }
    void SetPoint(int x,int y,uint32_t c) override { data_.at(y*pitch_/4+x)=c; }
    void Update(const void* data,TVPTextureFormat::e,int pitch,const tTVPRect& rect) override {
        for(int y=0;y<rect.get_height();++y)
            std::memcpy(GetScanLineForWrite(rect.top+y),static_cast<const char*>(data)+y*pitch,rect.get_width()*4);
    }
    cocos2d::Texture2D* GetAdapterTexture(cocos2d::Texture2D* p) override { return p; }
};
class tTVPBitmap : public tTVPSoftwareTexture2D {
public:
    bool IsOpaque=true;
    tTVPBitmap(int w,int h):tTVPSoftwareTexture2D(nullptr,0,w,h,TVPTextureFormat::RGBA) {}
    bool Is32bit() const { return true; }
    const void* GetBits() { return GetScanLineForRead(0); }
};
class tTJSBinaryStream {
public:
    size_t GetPosition();
    size_t GetSize();
    size_t Read(void*,size_t);
    void ReadBuffer(void*,size_t);
    void SetPosition(size_t);
};
#define TVPThrowExceptionMessage(...) throw std::runtime_error("JPEG error")
void krkrvita_boot_trace(const char*) {}
class iTVPRenderMethod {};
class tRenderTexRectArray {
public:
    using Element=std::pair<iTVPTexture2D*,tTVPRect>;
    const Element* data;
    size_t count;
    tRenderTexRectArray(const Element* d,size_t c):data(d),count(c) {}
    template<size_t N> tRenderTexRectArray(const Element (&d)[N]):data(d),count(N) {}
    size_t size() const { return count; }
    const Element& operator[](size_t i) const { return data[i]; }
};
struct tTVPPointD { double x,y; };
class tRenderTexQuadArray {
public:
    using Element=std::pair<iTVPTexture2D*,const tTVPPointD*>;
    const Element* data;
    size_t count;
    template<size_t N> tRenderTexQuadArray(const Element (&d)[N]):data(d),count(N) {}
    size_t size() const { return count; }
    const Element& operator[](size_t i) const { return data[i]; }
};
class iTVPRenderManager {
public:
    int calls=0;
    int quad_calls=0;
    uint32_t quad_pixel=0;
    const tTVPPointD* quad_points=nullptr;
    void OperateTriangles(iTVPRenderMethod*,int,iTVPTexture2D*,iTVPTexture2D*,
                          const tTVPRect&,const tTVPPointD*,const tRenderTexQuadArray& input) {
        ++quad_calls;
        assert(input[0].first->GetWidth()==961 && input[0].first->GetHeight()==545);
        assert(input[0].first->GetPitch()==964*4);
        quad_pixel=input[0].first->GetPoint(55,33);
        quad_points=input[0].second;
    }
    void OperatePerspective(iTVPRenderMethod* m,int n,iTVPTexture2D* t,iTVPTexture2D* r,
                            const tTVPRect& c,const tTVPPointD* p,const tRenderTexQuadArray& in) {
        OperateTriangles(m,n,t,r,c,p,in);
    }
    void OperateRect(iTVPRenderMethod*,iTVPTexture2D* target,iTVPTexture2D*,
                     const tTVPRect& dest,const tRenderTexRectArray& sources) {
        ++calls;
        for(int y=0;y<dest.get_height();++y)
            for(int x=0;x<dest.get_width();++x) {
                uint32_t color=0;
                for(size_t i=0;i<sources.size();++i)
                    color^=sources[i].first->GetPoint(sources[i].second.left+x,sources[i].second.top+y);
                target->SetPoint(dest.left+x,dest.top+y,color);
            }
    }
};
#include "../src/engine/vita/half_texture.inc"

int main() {
    using namespace krkrvita;
    image_canvas_width=1920; image_canvas_height=1080;
    assert(!image_scale_eligible(1920,1080));
    half_images=true;
    assert(image_scale_eligible(1920,1080));
    assert(!image_scale_eligible(0,1080) && !image_scale_eligible(640,480));
    image_canvas_width=640; image_canvas_height=480;
    assert(!image_scale_eligible(1920,1080));
    image_canvas_width=1920; image_canvas_height=1080;
    const uint32_t alpha[]={0x000000ff,0x000000ff,0x000000ff,0xffff0000};
    assert(image_box_pixel(alpha,2,2,2,0,0)==0x40ff0000);
    tTVPBitmap original(961,545);
    for(int y=0;y<545;++y) for(int x=0;x<961;++x)
        original.SetPoint(x,y,0xff000000u | ((x&255)<<8) | (y&255));
    std::unique_ptr<iTVPTexture2D> image(tTVPSoftwareTexture2D_halfscale::create(&original));
    auto& reduced=static_cast<tTVPSoftwareTexture2D_halfscale&>(*image);
    assert(image->GetWidth()==961 && image->GetHeight()==545);
    assert(image->GetInternalWidth()==484 && image->GetInternalHeight()==273);
    const auto bytes=image->GetBitmapSize();
    assert(bytes==484*4*273);
    tTVPSoftwareTexture2D output(nullptr,0,40,75,TVPTextureFormat::RGBA);
    iTVPRenderManager manager;
    tRenderTexRectArray::Element source[]={{image.get(),tTVPRect(5,7,45,82)}};
    assert(TVPRenderHalfImages(&manager,nullptr,&output,&output,tTVPRect(0,0,40,75),source));
    assert(manager.calls==3 && reduced.reduced() && image->GetBitmapSize()==bytes);
    for(int y=0;y<75;++y) for(int x=0;x<40;++x) {
        const int px=image_sample_axis(x+5,961,481), py=image_sample_axis(y+7,545,273);
        assert(output.GetPoint(x,y)==image_box_pixel(static_cast<const uint32_t*>(original.GetBits()),
            original.GetPitch()/4,961,545,px,py));
    }
    assert(!TVPRenderHalfImages(&manager,nullptr,&output,&output,tTVPRect(0,0,0,1),source));
    tTVPSoftwareTexture2D scaled(nullptr,0,20,37,TVPTextureFormat::RGBA);
    assert(!TVPRenderHalfImages(&manager,nullptr,&scaled,&scaled,tTVPRect(0,0,20,37),source,false));
    assert(TVPRenderHalfImages(&manager,nullptr,&scaled,&scaled,tTVPRect(0,0,20,37),source));
    for(int y=0;y<37;++y) for(int x=0;x<20;++x) {
        const int px=image_sample_axis(5+(x+0.5)*40/20-0.5,961,481);
        const int py=image_sample_axis(7+(y+0.5)*75/37-0.5,545,273);
        assert(scaled.GetPoint(x,y)==image_box_pixel(static_cast<const uint32_t*>(original.GetBits()),
            original.GetPitch()/4,961,545,px,py));
    }
    std::unique_ptr<iTVPTexture2D> second(tTVPSoftwareTexture2D_halfscale::create(&original));
    tTVPSoftwareTexture2D rule(nullptr,0,40,75,TVPTextureFormat::RGBA);
    for(int y=0;y<75;++y) for(int x=0;x<40;++x) rule.SetPoint(x,y,y*40+x);
    tRenderTexRectArray::Element transition[]={source[0],{second.get(),tTVPRect(55,17,95,92)},
        {&rule,tTVPRect(0,0,40,75)}};
    assert(TVPRenderHalfImages(&manager,nullptr,&output,&output,tTVPRect(0,0,40,75),transition));
    for(int y=0;y<75;++y) for(int x=0;x<40;++x) {
        uint32_t expected=rule.GetPoint(x,y);
        for(int n=0;n<2;++n) expected^=image_box_pixel(static_cast<const uint32_t*>(original.GetBits()),
            original.GetPitch()/4,961,545,image_sample_axis(x+(n?55:5),961,481),
            image_sample_axis(y+(n?17:7),545,273));
        assert(output.GetPoint(x,y)==expected);
    }
    assert(reduced.reduced() && static_cast<tTVPSoftwareTexture2D_halfscale&>(*second).reduced());
    const tTVPPointD corners[]={{0,0},{960,10},{0,544},{960,10},{0,544},{960,544}};
    tRenderTexQuadArray::Element quad[]={{image.get(),corners}};
    assert(TVPRenderHalfQuads(&manager,nullptr,2,&output,&output,tTVPRect(0,0,40,75),corners,quad,false));
    assert(manager.quad_calls==1 && manager.quad_points==corners && reduced.reduced());
    assert(manager.quad_pixel==image_box_pixel(static_cast<const uint32_t*>(original.GetBits()),
        original.GetPitch()/4,961,545,image_sample_axis(55,961,481),image_sample_axis(33,545,273)));
    assert(TVPRenderHalfQuads(&manager,nullptr,1,&output,&output,tTVPRect(0,0,40,75),corners,quad,true));
    assert(manager.quad_calls==2 && reduced.reduced());
    source[0].second.left=-1;
    assert(!TVPRenderHalfImages(&manager,nullptr,&output,&output,tTVPRect(0,0,40,75),source));
    assert(image->GetPitch()==964*4 && !reduced.reduced());
    assert(image->GetBitmapSize()==964*4*545);
    image->SetPoint(3,4,0x12345678);
    assert(image->GetPoint(3,4)==0x12345678);
    auto* line=static_cast<uint32_t*>(image->GetScanLineForWrite(4));
    line[3]=0x87654321;
    assert(image->GetPoint(3,4)==0x87654321);
    std::puts("half texture: opt-in/canvas eligibility, alpha-correct box, odd sizes/pitch, cropped/stretch/transition tiles, affine/perspective logical views, empty/invalid rect and raw read/write promotion PASS");
}
