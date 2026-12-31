#pragma once
#include "viewer.h"
#include <span>
#include <objidl.h>

size_t checkedSize(UINT w, UINT h);
Region selectArea(UINT w, UINT h, Region region, SIZE bounds);
Picture decodeStill(IStream *stream, Region region, SIZE bounds, bool exactSize = false);
Picture designPreview(bool psd, std::span<const BYTE> bytes, const Path *diskFile, std::stop_token cancel,
                      Region region, SIZE bounds, const Image *reference);
