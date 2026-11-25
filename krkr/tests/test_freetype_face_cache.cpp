#include "krkrvita/freetype_face_cache.hpp"
#include FT_SYNTHESIS_H
#include <fstream>
#include <iterator>
#include <thread>
#include <cstdio>
#include <stdexcept>

using namespace krkrvita;
#define check(ok) do { if(!(ok)) throw std::runtime_error("cache oracle mismatch at line " + std::to_string(__LINE__)); } while(false)
struct Source final : FreeTypeSource {
    std::vector<unsigned char> bytes;
    explicit Source(const char* path) {
        std::ifstream input(path, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(input), {});
        check(!bytes.empty());
    }
    unsigned long size() override { return bytes.size(); }
    void read(unsigned long offset, unsigned char* dest, unsigned long count) override {
        if(offset > bytes.size() || count > bytes.size()-offset) throw std::runtime_error("short read");
        std::copy_n(bytes.data()+offset,count,dest);
    }
};
static std::u16string convert(const char* text) {
    std::u16string value;
    if(text) while(*text) value+=static_cast<unsigned char>(*text++);
    return value;
}
static std::uint64_t render(FT_Face face, int style, unsigned code) {
    const auto flags=(style&4?FT_LOAD_TARGET_MONO:FT_LOAD_NO_BITMAP) |
        (style&8?FT_LOAD_NO_HINTING|FT_LOAD_NO_AUTOHINT:0);
    check(!FT_Load_Glyph(face, FT_Get_Char_Index(face,code), flags));
    if(style&1) FT_GlyphSlot_Embolden(face->glyph);
    if(style&2) FT_GlyphSlot_Oblique(face->glyph);
    std::uint64_t hash=1469598103934665603ULL;
    auto mix=[&](long n) { hash=(hash^static_cast<std::uint64_t>(n))*1099511628211ULL; };
    mix(face->size->metrics.ascender); mix(face->size->metrics.descender);
    mix(face->glyph->advance.x); mix(face->glyph->advance.y);
    mix(face->glyph->metrics.horiAdvance); mix(face->glyph->metrics.vertAdvance);
    check(!FT_Render_Glyph(face->glyph,style&4?FT_RENDER_MODE_MONO:FT_RENDER_MODE_NORMAL));
    const auto& b=face->glyph->bitmap;
    mix(b.width); mix(b.rows); mix(b.pitch); mix(b.pixel_mode);
    mix(face->glyph->bitmap_left); mix(face->glyph->bitmap_top);
    for(unsigned y=0;y<b.rows;++y) for(unsigned x=0;x<(b.pixel_mode==FT_PIXEL_MODE_MONO?(b.width+7)/8:b.width);++x)
        mix(b.buffer[y*b.pitch+x]);
    return hash;
}
static FreeTypeGlyphMetrics load_metrics(FT_Face face, int style, unsigned code) {
    const auto flags=(style&4?FT_LOAD_TARGET_MONO:FT_LOAD_NO_BITMAP) |
        (style&8?FT_LOAD_NO_HINTING|FT_LOAD_NO_AUTOHINT:0);
    check(!FT_Load_Glyph(face, FT_Get_Char_Index(face,code), flags));
    if(style&1) FT_GlyphSlot_Embolden(face->glyph);
    if(style&2) FT_GlyphSlot_Oblique(face->glyph);
    return {face->glyph->metrics, face->glyph->advance};
}
static bool same(const FreeTypeGlyphMetrics& a, const FreeTypeGlyphMetrics& b) {
    const auto& x=a.metrics; const auto& y=b.metrics;
    return x.width==y.width && x.height==y.height && x.horiBearingX==y.horiBearingX &&
        x.horiBearingY==y.horiBearingY && x.horiAdvance==y.horiAdvance &&
        x.vertBearingX==y.vertBearingX && x.vertBearingY==y.vertBearingY &&
        x.vertAdvance==y.vertAdvance && a.advance.x==b.advance.x && a.advance.y==b.advance.y;
}
int main(int argc,char**argv) try {
    check(argc==2);
    FT_Library library; check(!FT_Init_FreeType(&library));
    FreeTypeFaceCache cache;
    unsigned files=0;
    auto factory=[&] { ++files; return std::make_shared<Source>(argv[1]); };
    auto first=cache.acquire(library,u"file:version1",0,factory,convert);
    check(bool(first)); const auto count=first->face->num_faces;
    for(int n=0;n<100;++n) {
        auto next=cache.acquire(library,u"file:version1",0,factory,convert);
        check(next==first && next->serial==first->serial); FreeTypeSize size(next);
    }
    check(files==1);
    unsigned cases=0;
    for(long index=0;index<count;++index) {
        auto entry=cache.acquire(library,u"file:version1",index,factory,convert);
        FT_Face a,b; check(!FT_New_Face(library,argv[1],index,&a)); check(!FT_New_Face(library,argv[1],index,&b));
        check(entry->source->names.size()==static_cast<std::size_t>(count));
        check(entry->source->names[index]==convert(a->family_name));
        const auto* os2=a->ascender>a->units_per_EM
            ? static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(a,ft_sfnt_os2)):nullptr;
        check(entry->ascent==font_em_ascent(a->units_per_EM,a->ascender,
            os2?os2->sTypoAscender:0,os2?os2->sTypoDescender:0));
        FreeTypeSize small(entry),large(entry);
        {
            std::lock_guard<std::recursive_mutex> lock(freetype_mutex());
            check(small.activate()); check(!FT_Set_Pixel_Sizes(entry->face,0,13));
            check(large.activate()); check(!FT_Set_Pixel_Sizes(entry->face,0,37));
            check(!FT_Set_Pixel_Sizes(a,0,13)); check(!FT_Set_Pixel_Sizes(b,0,37));
            for(int style:{0,1,2,3,4,8}) for(unsigned code:{32,65,77,0x3042,0x65e5,0xffff}) {
                check(small.activate()); check(!small.activate());
                check(render(entry->face,style,code)==render(a,style,code));
                check(large.activate()); check(render(entry->face,style,code)==render(b,style,code));
                ++cases;
            }
        }
        {
            // Metrics recorded through one size must equal a fresh load through
            // a size created later, as when Yuri re-creates tFreeTypeFace.
            std::lock_guard<std::recursive_mutex> lock(freetype_mutex());
            auto& metrics=freetype_glyph_metrics_cache();
            for(int style:{0,1,2,3,4,8}) for(unsigned code:{32,65,77,0x3042,0x65e5,0xffff}) {
                const YuriGlyphCacheKey key{code,static_cast<std::uint32_t>(style),13,entry->serial};
                small.activate(); metrics.store(key,load_metrics(entry->face,style,code));
                FreeTypeSize fresh(entry); fresh.activate(); check(!FT_Set_Pixel_Sizes(entry->face,0,13));
                FreeTypeGlyphMetrics cached{};
                check(metrics.find(key,cached) && same(cached,load_metrics(entry->face,style,code)));
                check(!metrics.find({code,static_cast<std::uint32_t>(style),37,entry->serial},cached));
                check(!metrics.find({code,static_cast<std::uint32_t>(style),13,entry->serial+1000},cached));
            }
        }
        auto worker=[&](FreeTypeSize& size,FT_Face reference) {
            for(int i=0;i<50;++i) {
                std::lock_guard<std::recursive_mutex> lock(freetype_mutex());
                size.activate(); check(render(entry->face,i%4,65)==render(reference,i%4,65));
            }
        };
        std::thread t1(worker,std::ref(small),a),t2(worker,std::ref(large),b);
        t1.join();t2.join(); FT_Done_Face(a);FT_Done_Face(b);
    }
    check(files==1);
    auto changed=cache.acquire(library,u"file:version2",0,factory,convert);
    check(changed!=first && changed->serial!=first->serial && files==2);
    auto ephemeral=cache.acquire(library,u"",0,factory,convert);
    auto ephemeral2=cache.acquire(library,u"",0,factory,convert);
    check(ephemeral!=ephemeral2 && files==4);
    auto bad=cache.acquire(library,u"file:version1",255,factory,convert);
    check(!bad);
    FreeTypeFaceCache bounded(2);
    for(int i=0;i<20;++i) { auto f=bounded.acquire(library,std::u16string(1,char16_t(i+1)),0,factory,convert); check(bool(f)); }
    check(bounded.resident_count()<=2);
    struct Empty final : FreeTypeSource {
        unsigned long size() override {return 0;}
        void read(unsigned long,unsigned char*,unsigned long n) override {if(n) throw std::runtime_error("empty");}
    };
    auto empty=cache.acquire(library,u"empty",0,[]{return std::make_shared<Empty>();},convert);
    check(!empty);
    bool truncated_rejected=false;
    try {
        auto truncated=cache.acquire(library,u"truncated",0,[&] {
            auto source=factory(); source->bytes.resize(8); return source;
        },convert);
        truncated_rejected=!truncated;
    } catch(const std::runtime_error& e) {truncated_rejected=std::string(e.what())=="short read";}
    check(truncated_rejected);
    struct Broken final : FreeTypeSource {
        unsigned long size() override {return 4096;}
        void read(unsigned long,unsigned char*,unsigned long) override {throw std::runtime_error("injected read failure");}
    };
    bool failed=false;
    try {cache.acquire(library,u"broken",0,[]{return std::make_shared<Broken>();},convert);}
    catch(const std::runtime_error& e) {failed=std::string(e.what())=="injected read failure";}
    check(failed);
    auto survivor=cache.acquire(library,u"survivor",0,factory,convert);
    FreeTypeSize alive(survivor);
    first.reset(); changed.reset(); ephemeral.reset(); ephemeral2.reset();
    cache.clear();bounded.clear();FT_Done_Library(library);
    alive.activate();check(!FT_Set_Pixel_Sizes(survivor->face,0,13));render(survivor->face,0,65);
    std::printf("FONT_CACHE_PASS faces=%ld cases=%u repeated-creation=100 file-opens=1 size13/37 styles/metrics/pixels/shared-metrics/owner-invalidation/two-threads/identity/custom-bypass/LRU/empty/truncated/read-error/invalid-index/live-shutdown\n",count,cases);
    return 0;
} catch(const std::exception&e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
