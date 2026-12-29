# Writes a file as a byte array into a .cpp:
#
#   cmake -DINPUT=font.ttf -DOUTPUT=font.cpp -DNAME=kFont -P embed.cmake
#
# Not a resource, because a static library does not hand its resources on.
file(READ "${INPUT}" _hex HEX)
string(LENGTH "${_hex}" _digits)
math(EXPR _size "${_digits} / 2")
string(REGEX REPLACE "(................................)" "\\1\n" _hex "${_hex}")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _hex "${_hex}")
file(WRITE "${OUTPUT}"
"// Made from a file by embed.cmake.
#include <cstddef>
namespace cx::wet {
extern const unsigned char ${NAME}[];
extern const std::size_t   ${NAME}Size;
const unsigned char ${NAME}[] = {
${_hex}
};
const std::size_t ${NAME}Size = ${_size};
} // namespace cx::wet
")
