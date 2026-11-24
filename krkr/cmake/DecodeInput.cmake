foreach(decode_unit LoadPNG LoadTLG)
    set(decode_original "${yuri_core}/visual/${decode_unit}.cpp")
    set(decode_output "${yuri_generated_dir}/${decode_unit}.cpp")
    list(FIND yuri_visual_sources "${decode_output}" decode_overlay)
    if(decode_overlay LESS 0)
        file(READ "${decode_original}" decode_text)
    else()
        file(READ "${decode_output}" decode_text)
    endif()
    string(PREPEND decode_text "#include \"krkrvita/decode_read_buffer.hpp\"\n")
    if(decode_unit STREQUAL "LoadPNG")
        string(REPLACE "PNG_read_data" "PNG_read_buffered_data" decode_text "${decode_text}")
        string(REPLACE "((tTJSBinaryStream *)png_get_io_ptr(png_ptr))"
            "((krkrvita::DecodeReadBuffer<tTJSBinaryStream> *)png_get_io_ptr(png_ptr))"
            decode_text "${decode_text}")
        string(REGEX REPLACE "(void TVPLoadPNG[(][^{]*[{])"
            "\\1\n\tkrkrvita::DecodeReadBuffer<tTJSBinaryStream> decode_input(*src);"
            decode_text "${decode_text}")
        string(REPLACE "png_set_read_fn(png_ptr,(png_voidp)src,"
            "png_set_read_fn(png_ptr,(png_voidp)&decode_input,"
            decode_text "${decode_text}")
        string(REPLACE "\tif(image) delete [] image;\n\n}"
            "\tif(image) delete [] image;\n\tdecode_input.Finish();\n\n}"
            decode_text "${decode_text}")
        string(FIND "${decode_text}" "void TVPLoadHeaderPNG(" decode_header_offset)
        if(decode_header_offset LESS 0)
            message(FATAL_ERROR "PNG header-only loader boundary moved")
        endif()
        string(SUBSTRING "${decode_text}" 0 ${decode_header_offset} decode_body)
        string(SUBSTRING "${decode_text}" ${decode_header_offset} -1 decode_header)
        string(REPLACE "(png_voidp)&decode_input" "(png_voidp)src" decode_header "${decode_header}")
        string(REPLACE "PNG_read_buffered_data" "PNG_read_data" decode_header "${decode_header}")
        set(decode_text "${decode_body}\nstatic void PNG_read_data(png_structp png_ptr, png_bytep data, png_size_t length)\n{\n\tstatic_cast<tTJSBinaryStream*>(png_get_io_ptr(png_ptr))->ReadBuffer(data, (tjs_uint)length);\n}\n${decode_header}")
    else()
        string(REGEX REPLACE "(void TVPLoadTLG5[(][^{]*)tTJSBinaryStream [*]src,"
            "\\1tTJSBinaryStream *input_stream,"
            decode_text "${decode_text}")
        string(REPLACE "\tunsigned char mark[12];\n\ttjs_int width, height, colors, blockheight;"
            "\tkrkrvita::DecodeReadBuffer<tTJSBinaryStream> decode_input(*input_stream);\n\tauto* src = &decode_input;\n\tunsigned char mark[12];\n\ttjs_int width, height, colors, blockheight;"
            decode_text "${decode_text}")
        string(REPLACE "\t\tif(outbuf[i]) TJSAlignedDealloc(outbuf[i]);\n}"
            "\t\tif(outbuf[i]) TJSAlignedDealloc(outbuf[i]);\n\tdecode_input.Finish();\n}"
            decode_text "${decode_text}")
    endif()
    foreach(decode_contract "decode_input.Finish();" "DecodeReadBuffer<tTJSBinaryStream> decode_input")
        string(FIND "${decode_text}" "${decode_contract}" decode_offset)
        if(decode_offset LESS 0)
            message(FATAL_ERROR "${decode_unit} buffered decode boundary moved: ${decode_contract}")
        endif()
    endforeach()
    file(CONFIGURE OUTPUT "${decode_output}" CONTENT "${decode_text}" @ONLY NEWLINE_STYLE UNIX)
    list(REMOVE_ITEM yuri_visual_sources "${decode_original}" "${decode_output}")
    list(APPEND yuri_visual_sources "${decode_output}")
endforeach()

file(READ "${yuri_generated_dir}/SysInitImpl.cpp" decode_sysinit)
string(PREPEND decode_sysinit "#include \"krkrvita/tlg_compose.hpp\"\n#include \"cpu_types.h\"\n")
string(REPLACE "\tTVPGL_ASM_Init();"
    "\tTVPGL_ASM_Init();\n\tkrkrvita::select_tlg5_compose(\n\t\t(TVPCPUFeatures & TVP_CPU_FAMILY_MASK) == TVP_CPU_FAMILY_ARM &&\n\t\t(TVPCPUFeatures & TVP_CPU_HAS_NEON), TVPTLG5ComposeColors3To4, TVPTLG5ComposeColors4To4);"
    decode_sysinit "${decode_sysinit}")
file(CONFIGURE OUTPUT "${yuri_generated_dir}/SysInitImpl.cpp"
    CONTENT "${decode_sysinit}" @ONLY NEWLINE_STYLE UNIX)
