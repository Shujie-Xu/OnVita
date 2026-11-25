function(krkrvita_font_cache_header variable)
    set(body "${${variable}}")
    string(PREPEND body "#include \"krkrvita/freetype_face_cache.hpp\"\n#include <type_traits>\n")
    string(REGEX REPLACE "tjs_int GetAscentUnits[(][)] const [{][^}]*[}]"
        "tjs_int GetAscentUnits() const;" body "${body}")
    string(REPLACE "private:\n\tvoid InvalidatePreparedGlyph()"
        "private:\n\tkrkrvita::FreeTypeReadCheck ActivateFace() const;\n\tFT_Outline OutlineCopy{};\n\tstd::vector<FT_Vector> OutlinePoints;\n\tstd::vector<std::remove_pointer_t<decltype(FT_Outline{}.tags)>> OutlineTags;\n\tstd::vector<std::remove_pointer_t<decltype(FT_Outline{}.contours)>> OutlineContours;\n\tvoid InvalidatePreparedGlyph()" body "${body}")
    foreach(method GetFirstChar GetAscent GetUnderline GetStrikeOut)
        string(REGEX REPLACE "(${method}[(][^{};]*[)]( const)? [{])"
            "\\1\n\t\tstd::lock_guard<std::recursive_mutex> font_lock(krkrvita::freetype_mutex());\n\t\tauto font_read = ActivateFace();" body "${body}")
    endforeach()
    foreach(method SetOption ClearOption GetOption GetHeight GetVitaMsGothicMetricState)
        string(REGEX REPLACE "(${method}[(][^{};]*[)]( const)? [{])"
            "\\1\n\t\tstd::lock_guard<std::recursive_mutex> font_lock(krkrvita::freetype_mutex());" body "${body}")
    endforeach()
    set(${variable} "${body}" PARENT_SCOPE)
endfunction()

function(krkrvita_font_cache_impl variable)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/vita/freetype_face.inc")
    set(body "${${variable}}")
    string(FIND "${body}" "class tGenericFreeTypeFace" begin)
    string(FIND "${body}" "tFreeTypeFace::tFreeTypeFace" end)
    if(begin LESS 0 OR end LESS begin)
        message(FATAL_ERROR "Yuri FreeType face implementation moved")
    endif()
    string(SUBSTRING "${body}" 0 ${begin} prefix)
    string(SUBSTRING "${body}" ${end} -1 suffix)
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/vita/freetype_face.inc" cached)
    set(body "${prefix}${cached}\n${suffix}")
    foreach(method GetGlyphCount GetCharcodeFromGlyphIndex GetFaceNameList SetHeight GetGlyphFromCharcode GetGlyphRectFromCharcode GetGlyphMetricsFromCharcode GetGlyphSizeFromCharcode LoadGlyphSlotFromCharcode GetOulineData)
        string(REGEX REPLACE "(tFreeTypeFace::${method}[(][^{};]*[)][ \t\r\n]*[{])"
            "\\1\n\tstd::lock_guard<std::recursive_mutex> font_lock(krkrvita::freetype_mutex());\n\tauto font_read = ActivateFace();" body "${body}")
    endforeach()
    foreach(symbol "tFreeTypeFace::tFreeTypeFace" "tFreeTypeFace::~tFreeTypeFace" TVPInitializeFont TVPUninitializeFreeFont)
        string(REGEX REPLACE "(${symbol}[(][^{};]*[)][ \t\r\n]*[{])"
            "\\1\n\tstd::lock_guard<std::recursive_mutex> font_lock(krkrvita::freetype_mutex());" body "${body}")
    endforeach()
    string(REPLACE "FTFace = Face->GetFTFace();" "FTFace = Face->GetFTFace();\n\tauto font_read = ActivateFace();" body "${body}")
    string(REPLACE "FT_Done_FreeType( FreeTypeLibrary );"
        "krkrvita::freetype_face_cache().clear();\n\t\tFT_Done_Library( FreeTypeLibrary );" body "${body}")
    string(REPLACE "return &pGlyphSlot->outline;" [=[
    OutlineCopy = pGlyphSlot->outline;
    OutlinePoints.clear(); OutlineTags.clear(); OutlineContours.clear();
    if(OutlineCopy.n_points) {
        OutlinePoints.assign(OutlineCopy.points, OutlineCopy.points + OutlineCopy.n_points);
        OutlineTags.assign(OutlineCopy.tags, OutlineCopy.tags + OutlineCopy.n_points);
    }
    if(OutlineCopy.n_contours)
        OutlineContours.assign(OutlineCopy.contours, OutlineCopy.contours + OutlineCopy.n_contours);
    OutlineCopy.points = OutlinePoints.data();
    OutlineCopy.tags = OutlineTags.data();
    OutlineCopy.contours = OutlineContours.data();
    return &OutlineCopy;]=] body "${body}")
    string(APPEND body [=[

krkrvita::FreeTypeReadCheck tFreeTypeFace::ActivateFace() const {
    auto& view = *static_cast<tGenericFreeTypeFace*>(Face)->view;
    if(view.activate()) const_cast<tFreeTypeFace*>(this)->InvalidatePreparedGlyph();
    return {view.entry.get()};
}
tjs_int tFreeTypeFace::GetAscentUnits() const {
    std::lock_guard<std::recursive_mutex> font_lock(krkrvita::freetype_mutex());
    return static_cast<tGenericFreeTypeFace*>(Face)->view->entry->ascent;
}
]=])
    set(${variable} "${body}" PARENT_SCOPE)
endfunction()

function(krkrvita_font_cache_registry variable)
    set(body "${${variable}}")
    string(PREPEND body "#include \"krkrvita/freetype_face_cache.hpp\"\n#include <sys/stat.h>\n")
    string(APPEND body [=[

bool TVPGetFontCacheIdentity(const ttstr& fontname, std::u16string& identity) {
    auto* info = TVPFindFont(fontname);
    if(!info) info = TVPFontNames.Find(TVPDefaultFontName);
    if(!info || info->Getter || info->Path.IsEmpty()) return false;
    const ttstr normalized = TVPNormalizeStorageName(info->Path);
    std::u16string storage(normalized.c_str());
    ttstr local(storage.substr(0, storage.find(u'>')).c_str());
    try { TVPGetLocalName(local); } catch(const eTJS&) { return false; }
    struct stat status{};
    if(stat(local.AsStdString().c_str(), &status) != 0) return false;
    const std::string version = std::to_string(status.st_size) + ":" +
        std::to_string(status.st_mtime) + ":" + std::to_string(status.st_ctime) + ":" + std::to_string(status.st_ino);
    identity = storage;
    identity.push_back(0);
    identity.append(version.begin(), version.end());
    return true;
}
]=])
    set(${variable} "${body}" PARENT_SCOPE)
endfunction()

function(krkrvita_font_cache_rasterizer variable)
    set(body "${${variable}}")
    string(REGEX REPLACE "(FreeTypeFontRasterizer::[~A-Za-z_]+[(][^{};]*[)]( const)?[ \t\r\n]*[{])"
        "\\1\n\tstd::lock_guard<std::recursive_mutex> font_lock(krkrvita::freetype_mutex());" body "${body}")
    set(${variable} "${body}" PARENT_SCOPE)
endfunction()

function(krkrvita_font_cache_bitmap file)
    file(READ "${file}" body)
    string(PREPEND body "#include \"krkrvita/freetype_face_cache.hpp\"\n")
    foreach(method ApplyFont GetTextSize GetFontGlyphDrawRect)
        set(before "${body}")
        string(REGEX REPLACE "(tTVPNativeBaseBitmap::${method}[(][^{};]*[)][ \t\r\n]*[{])"
            "\\1\n\tstd::lock_guard<std::recursive_mutex> font_lock(krkrvita::freetype_mutex());" body "${body}")
        if(body STREQUAL before)
            message(FATAL_ERROR "Yuri FreeType bitmap boundary moved: ${method}")
        endif()
    endforeach()
    file(CONFIGURE OUTPUT "${file}" CONTENT "${body}" @ONLY)
endfunction()
