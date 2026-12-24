#pragma once

#include <memory>

#include "platform/decoder.h"

// Ogg Opus decoder backed by the vendored libopusfile/libopus/libogg.
std::unique_ptr<AudioDecoder> make_opus_decoder();
