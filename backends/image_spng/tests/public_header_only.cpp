// Compiles only if the public header needs no libspng or zlib header or include path.
#include <coil/image_spng/png.hpp>

using PublicDecode = decltype(&coil::image_spng::decodePng);
