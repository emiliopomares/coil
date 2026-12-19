cmake_minimum_required(VERSION 3.28)
# Turns a file into a C++ source with a function returning its bytes (SPEC-0032 Q2: C++23 has no
# #embed). Run as a script:
#   cmake -DINPUT=<file> -DOUTPUT=<file.cpp> -DFUNCTION=<name> -DKIND=<bytes|text> -P embed_file.cmake
# KIND bytes: the function returns std::span<const std::byte>; text: std::string_view.
# The function is declared in src/embedded_files.hpp, in namespace coil::text_freetype::detail.
file(READ "${INPUT}" hex HEX)
string(LENGTH "${hex}" hex_length)
math(EXPR size "${hex_length} / 2")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
# One line per 32 bytes keeps the generated file readable in an editor.
string(REGEX REPLACE "((0x..,){32})" "\\1\n    " bytes "${bytes}")

if(KIND STREQUAL "bytes")
    set(return_type "std::span<const std::byte>")
    set(body "return std::as_bytes(std::span{kData});")
elseif(KIND STREQUAL "text")
    set(return_type "std::string_view")
    set(body "return {reinterpret_cast<const char*>(kData.data()), kData.size()};")
else()
    message(FATAL_ERROR "embed_file.cmake: KIND must be bytes or text, not '${KIND}'")
endif()

get_filename_component(input_name "${INPUT}" NAME)
file(WRITE "${OUTPUT}" "// Generated from ${input_name} by embed_file.cmake (SPEC-0032). Do not edit.
#include \"embedded_files.hpp\"

#include <array>
#include <cstddef>
#include <span>
#include <string_view>

namespace coil::text_freetype::detail {

namespace {

const std::array<unsigned char, ${size}> kData = {
    ${bytes}
};

} // namespace

${return_type} ${FUNCTION}() noexcept {
    ${body}
}

} // namespace coil::text_freetype::detail
")
