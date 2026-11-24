if(NOT KRKRVITA_ENABLE_OPENGL_COMPOSITOR)
    set(render_output "${yuri_generated_dir}/RenderManager.cpp")
    file(READ "${render_output}" render_text)
    string(PREPEND render_text "#include \"tjsCommHead.h\"\n#include \"GraphicsLoaderIntf.h\"\n#include \"krkrvita/fused_decode.hpp\"\nextern bool TVPIsBuiltinGraphicRouter(const tTVPGraphicHandlerType*);\n")
    string(APPEND render_text "\niTVPTexture2D* TVPCreateReducedImage(tTJSBinaryStream* s, tTVPGraphicHandlerType* h, std::vector<tTVPGraphicMetaInfoPair>** m) {\n    if (!dynamic_cast<tTVPSoftwareRenderManager*>(TVPGetRenderManager())) return nullptr;\n    return tTVPSoftwareTexture2D_logical::image(s, h, m, krkrvita::bitmap_scale());\n}\n")
    file(CONFIGURE OUTPUT "${render_output}" CONTENT "${render_text}" @ONLY)
    set(graphics_output "${yuri_generated_dir}/GraphicsLoaderIntf.cpp")
    file(READ "${graphics_output}" graphics_text)
    krkrvita_require_replace(graphics_text "static iTVPTexture2D *TVPInternalLoadTexture("
        "#include \"${CMAKE_CURRENT_SOURCE_DIR}/src/engine/vita/fused_router.inc\"\nextern iTVPTexture2D* TVPCreateReducedImage(tTJSBinaryStream*, tTVPGraphicHandlerType*, std::vector<tTVPGraphicMetaInfoPair>**);\nstatic iTVPTexture2D *TVPInternalLoadTexture("
        )
    krkrvita_require_replace(graphics_text "if (auto* texture = TVPGetRenderManager()->CreateTexture2D(holder.Get())) return texture;"
        "if (auto* texture = TVPGetRenderManager()->CreateTexture2D(holder.Get())) return texture;\n\tif (auto* texture = TVPCreateReducedImage(holder.Get(), handler, MetaInfo)) return texture;"
        )
    file(CONFIGURE OUTPUT "${graphics_output}" CONTENT "${graphics_text}" @ONLY)
endif()
